// SPDX-License-Identifier: MIT
//! Lock-free request/retained-byte admission with ownership-based release.

use std::sync::atomic::{AtomicUsize, Ordering};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct InvalidBudget;

pub struct Budget {
    max_requests: usize,
    max_bytes: usize,
    requests: AtomicUsize,
    bytes: AtomicUsize,
}

/// Non-cloneable reservation. Keep it alive until queued or running work
/// actually completes, not merely until the client disconnects.
#[must_use]
pub struct Reservation<'a> {
    budget: &'a Budget,
    retained_bytes: usize,
}

// Keep the CAS loop compatible with the declared minimum Rust version rather
// than relying on a newly renamed atomic convenience method.
fn reserve(counter: &AtomicUsize, amount: usize, cap: usize) -> bool {
    let mut current = counter.load(Ordering::Relaxed);
    loop {
        let Some(next) = current.checked_add(amount).filter(|&value| value <= cap) else {
            return false;
        };
        match counter.compare_exchange_weak(current, next, Ordering::AcqRel, Ordering::Relaxed) {
            Ok(_) => return true,
            Err(observed) => current = observed,
        }
    }
}

impl Budget {
    pub fn new(max_requests: usize, max_bytes: usize) -> Result<Self, InvalidBudget> {
        if max_requests == 0 || max_bytes == 0 {
            return Err(InvalidBudget);
        }
        Ok(Self {
            max_requests,
            max_bytes,
            requests: AtomicUsize::new(0),
            bytes: AtomicUsize::new(0),
        })
    }

    // The C++ completion guard owns a matching release for every raw charge.
    pub(crate) fn acquire_charge(&self, retained_bytes: usize) -> bool {
        if retained_bytes > self.max_bytes {
            return false;
        }
        if !reserve(&self.requests, 1, self.max_requests) {
            return false;
        }
        if !reserve(&self.bytes, retained_bytes, self.max_bytes) {
            self.requests.fetch_sub(1, Ordering::AcqRel);
            return false;
        }
        true
    }

    // Call only once per successful acquire_charge, with the same byte count.
    pub(crate) fn release_charge(&self, retained_bytes: usize) {
        self.bytes.fetch_sub(retained_bytes, Ordering::AcqRel);
        self.requests.fetch_sub(1, Ordering::AcqRel);
    }

    pub fn try_acquire(&self, retained_bytes: usize) -> Option<Reservation<'_>> {
        if !self.acquire_charge(retained_bytes) {
            return None;
        }
        Some(Reservation {
            budget: self,
            retained_bytes,
        })
    }

    pub fn outstanding_requests(&self) -> usize {
        self.requests.load(Ordering::Acquire)
    }

    pub fn outstanding_bytes(&self) -> usize {
        self.bytes.load(Ordering::Acquire)
    }
}

impl Drop for Reservation<'_> {
    fn drop(&mut self) {
        self.budget.release_charge(self.retained_bytes);
    }
}

#[cfg(test)]
mod tests {
    use super::Budget;
    use std::sync::Barrier;

    #[test]
    fn rollback_and_drop() {
        let budget = Budget::new(2, 8).unwrap();
        let a = budget.try_acquire(7).unwrap();
        assert!(budget.try_acquire(2).is_none());
        assert_eq!(budget.outstanding_requests(), 1);
        let b = budget.try_acquire(1).unwrap();
        assert!(budget.try_acquire(0).is_none());
        drop(a);
        assert_eq!(budget.outstanding_bytes(), 1);
        drop(b);
        assert_eq!(budget.outstanding_requests(), 0);
        assert_eq!(budget.outstanding_bytes(), 0);
    }

    #[test]
    fn concurrent_caps() {
        let budget = Budget::new(4, 20).unwrap();
        let barrier = Barrier::new(16);
        std::thread::scope(|scope| {
            for _ in 0..16 {
                scope.spawn(|| {
                    for _ in 0..500 {
                        let lease = budget.try_acquire(5);
                        barrier.wait();
                        assert!(budget.outstanding_requests() <= 4);
                        assert!(budget.outstanding_bytes() <= 20);
                        barrier.wait();
                        drop(lease);
                        barrier.wait();
                        assert_eq!(budget.outstanding_requests(), 0);
                        assert_eq!(budget.outstanding_bytes(), 0);
                        barrier.wait();
                    }
                });
            }
        });
    }
}
