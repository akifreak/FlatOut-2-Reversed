/// CPython 3.14's iteration order for insertion-only sets of PE32 addresses.
/// Only used where set iteration dictates the order of decoded windows.
pub(super) struct AddressSet {
    slots: Vec<Option<u32>>,
    len: usize,
}

impl AddressSet {
    pub(super) fn new() -> Self {
        Self {
            slots: vec![None; 8],
            len: 0,
        }
    }

    fn slot(&self, value: u32) -> usize {
        let mask = self.slots.len() - 1;
        // All u32s hash to themselves with the oracle's 64-bit Python.
        let mut perturb = value as usize;
        let mut i = perturb & mask;
        loop {
            let probes = if i + 9 <= mask { 9 } else { 0 };
            for slot in i..=i + probes {
                if self.slots[slot].is_none() || self.slots[slot] == Some(value) {
                    return slot;
                }
            }
            perturb >>= 5;
            i = (i.wrapping_mul(5).wrapping_add(1).wrapping_add(perturb)) & mask;
        }
    }

    fn resize(&mut self, minimum: usize) {
        let size = (minimum + 1).next_power_of_two().max(8);
        if size == 8 && self.slots.len() == 8 {
            return;
        }
        let old = std::mem::replace(&mut self.slots, vec![None; size]);
        for value in old.into_iter().flatten() {
            let slot = self.slot(value);
            self.slots[slot] = Some(value);
        }
    }

    pub(super) fn insert(&mut self, value: u32) -> bool {
        let slot = self.slot(value);
        if self.slots[slot].is_some() {
            return false;
        }
        self.slots[slot] = Some(value);
        self.len += 1;
        if self.len * 5 >= (self.slots.len() - 1) * 3 {
            self.resize(self.len * if self.len > 50_000 { 2 } else { 4 });
        }
        true
    }

    pub(super) fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub(super) fn len(&self) -> usize {
        self.len
    }

    pub(super) fn iter(&self) -> impl Iterator<Item = u32> + '_ {
        self.slots.iter().flatten().copied()
    }

    pub(super) fn contains(&self, value: u32) -> bool {
        self.slots[self.slot(value)].is_some()
    }

    fn reserve_update(&mut self, incoming: usize) {
        if (self.len + incoming) * 5 >= (self.slots.len() - 1) * 3 {
            self.resize((self.len + incoming) * 2);
        }
    }

    pub(super) fn from_dict(keys: impl ExactSizeIterator<Item = u32>) -> Self {
        let mut set = Self::new();
        set.reserve_update(keys.len());
        for value in keys {
            set.insert(value);
        }
        set
    }

    pub(super) fn update(&mut self, incoming: &Self) {
        if incoming.is_empty() {
            return;
        }
        self.reserve_update(incoming.len);
        if self.is_empty() && self.slots.len() == incoming.slots.len() {
            self.slots.copy_from_slice(&incoming.slots);
            self.len = incoming.len;
            return;
        }
        for value in incoming.iter() {
            self.insert(value);
        }
    }

    pub(super) fn copy(&self) -> Self {
        let mut result = Self::new();
        result.update(self);
        result
    }

    pub(super) fn intersection(&self, other: &Self) -> Self {
        let (large, small) = if other.len > self.len {
            (other, self)
        } else {
            (self, other)
        };
        let mut result = Self::new();
        for key in small.iter().filter(|&key| large.contains(key)) {
            result.insert(key);
        }
        result
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn colliding_integer_keys_follow_the_oracle_slot_order() {
        let mut arms = AddressSet::new();
        for value in [0x1030, 0x1020, 0x1010] {
            arms.insert(value);
        }
        assert_eq!(arms.iter().collect::<Vec<_>>(), [0x1030, 0x1010, 0x1020]);
        for value in [0x1040, 0x1060, 0x1050] {
            arms.insert(value);
        }
        assert_eq!(
            arms.iter().collect::<Vec<_>>(),
            [0x1020, 0x1040, 0x1060, 0x1030, 0x1010, 0x1050]
        );
    }
}
