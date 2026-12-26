// SPDX-License-Identifier: MIT
//! Online multivariate pairwise-deletion statistics with bounded staging.

pub const MAX_DIMENSIONS: usize = 32;
pub const PAIRS: usize = MAX_DIMENSIONS * MAX_DIMENSIONS;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Pair {
    pub count: u64,
    pub mean_x: f64,
    pub mean_y: f64,
    pub co_moment: f64,
    pub m2_x: f64,
    pub m2_y: f64,
}

impl Pair {
    fn finite(self) -> bool {
        [
            self.mean_x,
            self.mean_y,
            self.co_moment,
            self.m2_x,
            self.m2_y,
        ]
        .iter()
        .all(|x| x.is_finite())
    }
}

fn valid_dimensions(dimensions: usize) -> bool {
    (1..=MAX_DIMENSIONS).contains(&dimensions)
}

pub fn observe(
    dimensions: usize,
    pairs: &mut [Pair; PAIRS],
    values: &[f64; MAX_DIMENSIONS],
    present_mask: u32,
) -> bool {
    if !valid_dimensions(dimensions) {
        return false;
    }
    let mask = if dimensions == 32 {
        u32::MAX
    } else {
        (1u32 << dimensions) - 1
    };
    if present_mask & !mask != 0
        || values
            .iter()
            .enumerate()
            .take(dimensions)
            .any(|(i, v)| present_mask & (1 << i) != 0 && !v.is_finite())
    {
        return false;
    }
    let mut staged = *pairs;
    for (i, &x) in values.iter().enumerate().take(dimensions) {
        if present_mask & (1 << i) == 0 {
            continue;
        }
        for (j, &y) in values.iter().enumerate().take(dimensions) {
            if present_mask & (1 << j) == 0 {
                continue;
            }
            let p = &mut staged[i * MAX_DIMENSIONS + j];
            let Some(count) = p.count.checked_add(1) else {
                return false;
            };
            let dx = x - p.mean_x;
            let dy = y - p.mean_y;
            p.mean_x += dx / count as f64;
            p.mean_y += dy / count as f64;
            let dy_after = y - p.mean_y;
            p.co_moment += dx * dy_after;
            p.m2_x += dx * (x - p.mean_x);
            p.m2_y += dy * dy_after;
            p.count = count;
            if !p.finite() {
                return false;
            }
        }
    }
    *pairs = staged;
    true
}

pub fn merge(
    dimensions: usize,
    target: &mut [Pair; PAIRS],
    other_dimensions: usize,
    other: &[Pair; PAIRS],
) -> bool {
    if !valid_dimensions(dimensions) || dimensions != other_dimensions {
        return false;
    }
    let mut staged = *target;
    for i in 0..dimensions {
        for j in 0..dimensions {
            let k = i * MAX_DIMENSIONS + j;
            let a = &mut staged[k];
            let b = other[k];
            let Some(count) = a.count.checked_add(b.count) else {
                return false;
            };
            if b.count == 0 {
                continue;
            }
            if a.count == 0 {
                *a = b;
                continue;
            }
            let na = a.count as f64;
            let nb = b.count as f64;
            let n = count as f64;
            let dx = b.mean_x - a.mean_x;
            let dy = b.mean_y - a.mean_y;
            a.co_moment += b.co_moment + dx * dy * na * nb / n;
            a.m2_x += b.m2_x + dx * dx * na * nb / n;
            a.m2_y += b.m2_y + dy * dy * na * nb / n;
            a.mean_x += dx * nb / n;
            a.mean_y += dy * nb / n;
            a.count = count;
            if !a.finite() {
                return false;
            }
        }
    }
    *target = staged;
    true
}

pub fn snapshot(
    dimensions: usize,
    pairs: &[Pair; PAIRS],
    counts: &mut [u64; PAIRS],
    covariance: &mut [f64; PAIRS],
    correlation: &mut [f64; PAIRS],
) {
    counts.fill(0);
    covariance.fill(0.0);
    correlation.fill(0.0);
    if !valid_dimensions(dimensions) {
        return;
    }
    for i in 0..dimensions {
        for j in 0..dimensions {
            let k = i * MAX_DIMENSIONS + j;
            let p = pairs[k];
            counts[k] = p.count;
            if p.count == 0 {
                continue;
            }
            let n = p.count as f64;
            covariance[k] = p.co_moment / n;
            if p.m2_x > 0.0 && p.m2_y > 0.0 {
                correlation[k] = covariance[k] / ((p.m2_x / n) * (p.m2_y / n)).sqrt();
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pairwise_missing_data_and_atomic_overflow() {
        let mut pairs = [Pair::default(); PAIRS];
        let mut values = [0.0; MAX_DIMENSIONS];
        values[0] = 1.0;
        values[1] = 2.0;
        assert!(observe(2, &mut pairs, &values, 3));
        values[0] = 3.0;
        values[1] = 6.0;
        assert!(observe(2, &mut pairs, &values, 3));
        values[0] = 5.0;
        values[1] = f64::NAN;
        assert!(observe(2, &mut pairs, &values, 1));
        let mut counts = [0; PAIRS];
        let mut covariance = [0.0; PAIRS];
        let mut correlation = [0.0; PAIRS];
        snapshot(2, &pairs, &mut counts, &mut covariance, &mut correlation);
        assert_eq!(counts[0], 3);
        assert_eq!(counts[1], 2);
        assert_eq!(covariance[1], 2.0);
        assert_eq!(correlation[1], 1.0);
        pairs[0].count = u64::MAX;
        let old = pairs;
        assert!(!observe(2, &mut pairs, &values, 1));
        assert_eq!(pairs, old);
    }
}
