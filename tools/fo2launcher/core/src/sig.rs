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
        Self::parse(PRODUCTION_KEY).expect("tools/release/minisign.pub is a valid minisign public key")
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
pub(crate) mod testkit {
    //! Test keys and signatures, generated at test time (the production secret key is never needed).
    use ed25519_compact::{KeyPair, Seed};

    pub struct TestKey {
        pair: KeyPair,
        id: [u8; 8],
    }

    pub fn b64(bytes: &[u8]) -> String {
        const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        let mut out = String::new();
        for chunk in bytes.chunks(3) {
            let n = (chunk[0] as u32) << 16
                | (*chunk.get(1).unwrap_or(&0) as u32) << 8
                | *chunk.get(2).unwrap_or(&0) as u32;
            for i in 0..4 {
                if i <= chunk.len() {
                    out.push(T[(n >> (18 - 6 * i) & 63) as usize] as char);
                } else {
                    out.push('=');
                }
            }
        }
        out
    }

    /// Unkeyed BLAKE2b-512 (RFC 7693), the prehash minisign's `ED` variant signs.
    fn blake2b(data: &[u8]) -> [u8; 64] {
        const IV: [u64; 8] = [
            0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
            0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179,
        ];
        const SIGMA: [[usize; 16]; 10] = [
            [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],
            [14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3],
            [11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4],
            [7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8],
            [9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13],
            [2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9],
            [12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11],
            [13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10],
            [6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5],
            [10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0],
        ];
        let mut h = IV;
        h[0] ^= 0x0101_0000 ^ 64;
        let mut compress = |block: &[u8], counter: u128, last: bool| {
            let mut m = [0u64; 16];
            for (i, word) in block.chunks(8).enumerate() {
                let mut bytes = [0u8; 8];
                bytes[..word.len()].copy_from_slice(word);
                m[i] = u64::from_le_bytes(bytes);
            }
            let mut v = [0u64; 16];
            v[..8].copy_from_slice(&h);
            v[8..].copy_from_slice(&IV);
            v[12] ^= counter as u64;
            v[13] ^= (counter >> 64) as u64;
            if last {
                v[14] = !v[14];
            }
            for round in 0..12 {
                let s = &SIGMA[round % 10];
                let mut g = |a: usize, b: usize, c: usize, d: usize, x: u64, y: u64| {
                    v[a] = v[a].wrapping_add(v[b]).wrapping_add(x);
                    v[d] = (v[d] ^ v[a]).rotate_right(32);
                    v[c] = v[c].wrapping_add(v[d]);
                    v[b] = (v[b] ^ v[c]).rotate_right(24);
                    v[a] = v[a].wrapping_add(v[b]).wrapping_add(y);
                    v[d] = (v[d] ^ v[a]).rotate_right(16);
                    v[c] = v[c].wrapping_add(v[d]);
                    v[b] = (v[b] ^ v[c]).rotate_right(63);
                };
                g(0, 4, 8, 12, m[s[0]], m[s[1]]);
                g(1, 5, 9, 13, m[s[2]], m[s[3]]);
                g(2, 6, 10, 14, m[s[4]], m[s[5]]);
                g(3, 7, 11, 15, m[s[6]], m[s[7]]);
                g(0, 5, 10, 15, m[s[8]], m[s[9]]);
                g(1, 6, 11, 12, m[s[10]], m[s[11]]);
                g(2, 7, 8, 13, m[s[12]], m[s[13]]);
                g(3, 4, 9, 14, m[s[14]], m[s[15]]);
            }
            for i in 0..8 {
                h[i] ^= v[i] ^ v[i + 8];
            }
        };
        let blocks: Vec<&[u8]> = data.chunks(128).collect();
        if blocks.is_empty() {
            compress(&[0u8; 128], 0, true);
        }
        for (i, block) in blocks.iter().enumerate() {
            let last = i + 1 == blocks.len();
            compress(block, if last { data.len() as u128 } else { (i as u128 + 1) * 128 }, last);
        }
        let mut out = [0u8; 64];
        for (i, word) in h.iter().enumerate() {
            out[i * 8..i * 8 + 8].copy_from_slice(&word.to_le_bytes());
        }
        out
    }

    impl TestKey {
        /// A deterministic key per `seed` byte (the test only needs distinct keys, not secrecy).
        pub fn new(seed: u8) -> Self {
            let pair = KeyPair::from_seed(Seed::new([seed; 32]));
            Self { pair, id: [seed; 8] }
        }

        /// The `minisign.pub` file content.
        pub fn public_file(&self) -> String {
            let mut raw = b"Ed".to_vec();
            raw.extend_from_slice(&self.id);
            raw.extend_from_slice(&self.pair.pk[..]);
            format!("untrusted comment: test key\n{}\n", b64(&raw))
        }

        /// The `.minisig` file content over `data`, in the prehashed (`ED`) variant `minisign -S` writes.
        pub fn sign(&self, data: &[u8]) -> Vec<u8> {
            let signature = self.pair.sk.sign(blake2b(data), None);
            let mut raw = b"ED".to_vec();
            raw.extend_from_slice(&self.id);
            raw.extend_from_slice(&signature[..]);
            let trusted = "timestamp:0";
            let mut global = signature[..].to_vec();
            global.extend_from_slice(trusted.as_bytes());
            let global = self.pair.sk.sign(global, None);
            format!(
                "untrusted comment: signature from test key\n{}\ntrusted comment: {trusted}\n{}\n",
                b64(&raw),
                b64(&global[..])
            )
            .into_bytes()
        }

        /// A `legacy` (non-prehashed `Ed`) signature, which must be refused.
        pub fn sign_legacy(&self, data: &[u8]) -> Vec<u8> {
            let signature = self.pair.sk.sign(data, None);
            let mut raw = b"Ed".to_vec();
            raw.extend_from_slice(&self.id);
            raw.extend_from_slice(&signature[..]);
            let trusted = "timestamp:0";
            let mut global = signature[..].to_vec();
            global.extend_from_slice(trusted.as_bytes());
            let global = self.pair.sk.sign(global, None);
            format!(
                "untrusted comment: legacy\n{}\ntrusted comment: {trusted}\n{}\n",
                b64(&raw),
                b64(&global[..])
            )
            .into_bytes()
        }

        pub fn trusted(&self) -> super::TrustedKey {
            super::TrustedKey::parse(&self.public_file()).unwrap()
        }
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
        assert!(key
            .trusted()
            .verify_sums(SUMS, forged.as_bytes())
            .is_err());
    }
}
