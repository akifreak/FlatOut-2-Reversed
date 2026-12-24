//! Minisign verification of `SHA256SUMS` (INTERFACES.md "Signatures"). The signature is checked over the exact bytes
//! of `SHA256SUMS` before any hash from it is used. The release key is a minisign 2 SLH-DSA key (the crate also
//! handles Ed25519, which the tests use); legacy non-prehashed signatures are refused, the trusted comment is not
//! used for anything, and there is no fallback: any failure is a `Verify` error.

use minisign_verify::{PublicKey, Signature};

/// The release public key (`tools/release/minisign.pub`), compiled in.
const PRODUCTION_KEY: &str = include_str!("../../../release/minisign.pub");

/// A minisign public key the launcher trusts.
#[derive(Clone, Debug)]
pub struct TrustedKey(PublicKey);

impl TrustedKey {
    /// The key compiled into the launcher.
    pub fn production() -> Self {
        Self::parse(PRODUCTION_KEY)
            .expect("tools/release/minisign.pub is a valid minisign public key")
    }

    /// A key in the `minisign.pub` file format (two lines). Tests use this with their own keys.
    pub fn parse(text: &str) -> Result<Self, String> {
        PublicKey::decode(text)
            .map(Self)
            .map_err(|error| format!("Invalid minisign public key: {error}"))
    }

    /// `signature` is the content of `SHA256SUMS.minisig`; `sums` the exact bytes of `SHA256SUMS`.
    pub fn verify_sums(&self, sums: &[u8], signature: &[u8]) -> Result<(), String> {
        let text = std::str::from_utf8(signature)
            .map_err(|_| "SHA256SUMS.minisig is not UTF-8".to_string())?;
        let signature = Signature::decode(text)
            .map_err(|error| format!("Invalid SHA256SUMS.minisig: {error}"))?;
        self.0
            .verify(sums, &signature, false)
            .map_err(|error| format!("SHA256SUMS signature check failed: {error}"))
    }
}

impl Default for TrustedKey {
    fn default() -> Self {
        Self::production()
    }
}

#[cfg(test)]
#[path = "../tests/common_sig.rs"]
pub(crate) mod testkit;

#[cfg(test)]
impl testkit::TestKey {
    pub fn trusted(&self) -> TrustedKey {
        TrustedKey::parse(&self.public_file()).unwrap()
    }
}

#[cfg(test)]
mod tests {
    use super::testkit::TestKey;
    use super::*;

    const SUMS: &[u8] = b"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  file\n";

    /// A real `minisign -G -W` (SLH-DSA) key and a real `minisign -S` signature over the sums, committed as
    /// public fixtures (the secret key was discarded): the production algorithm's path.
    #[test]
    fn a_real_minisign2_slh_dsa_signature_verifies() {
        let dir = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/sig");
        let read = |name: &str| std::fs::read(dir.join(name)).unwrap();
        let key = TrustedKey::parse(&String::from_utf8(read("t.pub")).unwrap()).unwrap();
        let (sums, sig) = (read("SHA256SUMS"), read("SHA256SUMS.minisig"));
        key.verify_sums(&sums, &sig).unwrap();
        let mut tampered = sums.clone();
        tampered[0] = b'b';
        assert!(key.verify_sums(&tampered, &sig).is_err());
        assert!(TrustedKey::production().verify_sums(&sums, &sig).is_err());
    }

    #[test]
    fn production_key_parses() {
        TrustedKey::production();
    }

    #[test]
    fn a_good_signature_verifies_and_anything_else_does_not() {
        let key = TestKey::new(1);
        let sig = key.sign(SUMS);
        key.trusted().verify_sums(SUMS, &sig).unwrap();
        // wrong key
        assert!(TestKey::new(2).trusted().verify_sums(SUMS, &sig).is_err());
        // the production key does not accept a test signature
        assert!(TrustedKey::production().verify_sums(SUMS, &sig).is_err());
        // tampered sums (one byte, and an appended newline)
        let mut tampered = SUMS.to_vec();
        tampered[0] = b'b';
        assert!(key.trusted().verify_sums(&tampered, &sig).is_err());
        let mut longer = SUMS.to_vec();
        longer.push(b'\n');
        assert!(key.trusted().verify_sums(&longer, &sig).is_err());
        // empty, garbage, non-UTF-8, legacy
        assert!(key.trusted().verify_sums(SUMS, b"").is_err());
        assert!(key.trusted().verify_sums(SUMS, b"garbage\n").is_err());
        assert!(key.trusted().verify_sums(SUMS, &[0xff, 0xfe]).is_err());
        assert!(key
            .trusted()
            .verify_sums(SUMS, &key.sign_legacy(SUMS))
            .is_err());
    }

    #[test]
    fn the_trusted_comment_is_covered_by_the_global_signature_only() {
        let key = TestKey::new(3);
        let text = String::from_utf8(key.sign(SUMS)).unwrap();
        let forged = text.replace("timestamp:0", "timestamp:1");
        assert!(key.trusted().verify_sums(SUMS, forged.as_bytes()).is_err());
    }
}
