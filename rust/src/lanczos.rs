// SPDX-License-Identifier: MIT
//! Bounded projected eigensolver matching the native Lanczos reference.
use std::mem::MaybeUninit;

pub const MAX_ITERATIONS: usize = 128;

/// Largest algebraic eigenpair of a projected real symmetric matrix.
/// Uses caller-owned initialized matrix and possibly uninitialized vectors.
/// The sweep count, thresholds and first-index tie breaking match C++.
pub fn jacobi_largest(
    matrix: &mut [f64],
    vectors: &mut [MaybeUninit<f64>],
    n: usize,
) -> Option<(f64, usize)> {
    if n == 0 || n > MAX_ITERATIONS || matrix.len() != n * n || vectors.len() != n * n {
        return None;
    }
    for (i, v) in vectors.iter_mut().enumerate() {
        v.write(if i / n == i % n { 1.0 } else { 0.0 });
    }
    // SAFETY: every element was initialized above, and storage is exclusive.
    let vectors =
        unsafe { std::slice::from_raw_parts_mut(vectors.as_mut_ptr().cast::<f64>(), n * n) };
    for _ in 0..32 {
        let mut diagonal_scale: f64 = 1.0;
        let mut largest_off_diagonal: f64 = 0.0;
        for p in 0..n {
            diagonal_scale = diagonal_scale.max(matrix[p * n + p].abs());
            for q in p + 1..n {
                largest_off_diagonal = largest_off_diagonal.max(matrix[p * n + q].abs());
            }
        }
        if largest_off_diagonal <= 8.0 * f64::EPSILON * diagonal_scale {
            break;
        }
        for p in 0..n {
            for q in p + 1..n {
                let apq = matrix[p * n + q];
                if apq.abs() <= 4.0 * f64::EPSILON * diagonal_scale {
                    continue;
                }
                let app = matrix[p * n + p];
                let aqq = matrix[q * n + q];
                let tau = (aqq - app) / (2.0 * apq);
                let t = (if tau >= 0.0 { 1.0 } else { -1.0 })
                    / (tau.abs() + (1.0 + tau * tau).sqrt());
                let c = 1.0 / (1.0 + t * t).sqrt();
                let s = t * c;
                matrix[p * n + p] = app - t * apq;
                matrix[q * n + q] = aqq + t * apq;
                matrix[p * n + q] = 0.0;
                matrix[q * n + p] = 0.0;
                for k in 0..n {
                    if k == p || k == q {
                        continue;
                    }
                    let akp = matrix[k * n + p];
                    let akq = matrix[k * n + q];
                    matrix[k * n + p] = c * akp - s * akq;
                    matrix[p * n + k] = matrix[k * n + p];
                    matrix[k * n + q] = s * akp + c * akq;
                    matrix[q * n + k] = matrix[k * n + q];
                }
                for k in 0..n {
                    let vkp = vectors[k * n + p];
                    let vkq = vectors[k * n + q];
                    vectors[k * n + p] = c * vkp - s * vkq;
                    vectors[k * n + q] = s * vkp + c * vkq;
                }
            }
        }
    }
    let mut eigenvalue = matrix[0];
    let mut index = 0;
    for i in 1..n {
        if matrix[i * n + i] > eigenvalue {
            eigenvalue = matrix[i * n + i];
            index = i;
        }
    }
    eigenvalue.is_finite().then_some((eigenvalue, index))
}

#[repr(C)]
pub struct JacobiResult {
    pub eigenvalue: f64,
    pub index: usize,
    pub ok: bool,
}

/// # Safety
/// Matrix must be initialized and vectors must be writable; both buffers
/// must be exclusive and cover n*n elements. Their ranges must not overlap.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_jacobi_v1(
    matrix: *mut f64,
    vectors: *mut f64,
    n: usize,
) -> JacobiResult {
    let failure = JacobiResult {
        eigenvalue: 0.0,
        index: 0,
        ok: false,
    };
    if n == 0 || n > MAX_ITERATIONS {
        return failure;
    }
    let len = n * n;
    if !crate::portable_ffi::valid(matrix, len) || !crate::portable_ffi::valid(vectors, len) {
        return failure;
    }
    let bytes = len * std::mem::size_of::<f64>();
    let a = matrix as usize;
    let b = vectors as usize;
    if a < b + bytes && b < a + bytes {
        return failure;
    }
    // SAFETY: validated ranges and caller contract establish disjoint storage.
    let matrix = unsafe { std::slice::from_raw_parts_mut(matrix, len) };
    let vectors =
        unsafe { std::slice::from_raw_parts_mut(vectors.cast::<MaybeUninit<f64>>(), len) };
    match jacobi_largest(matrix, vectors, n) {
        Some((eigenvalue, index)) => JacobiResult {
            eigenvalue,
            index,
            ok: true,
        },
        None => failure,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn eigenpair_and_tie_break() {
        let mut a = [2.0, 1.0, 1.0, 2.0];
        let mut v = [MaybeUninit::uninit(); 4];
        let (value, index) = jacobi_largest(&mut a, &mut v, 2).unwrap();
        assert_eq!(value, 3.0);
        for row in 0..2 {
            // SAFETY: successful solver initializes all vector entries.
            let x = unsafe { v[row * 2 + index].assume_init() };
            let y = unsafe { v[(1 - row) * 2 + index].assume_init() };
            assert!((2.0 * x + y - value * x).abs() < 1e-14);
        }
        let mut tied = [3.0, 0.0, 0.0, 3.0];
        assert_eq!(jacobi_largest(&mut tied, &mut v, 2), Some((3.0, 0)));
    }

    #[test]
    fn rejects_invalid_workspace() {
        assert!(jacobi_largest(&mut [], &mut [], 0).is_none());
        assert!(jacobi_largest(&mut [], &mut [], MAX_ITERATIONS + 1).is_none());
        let mut a = [1.0; 4];
        let p = a.as_mut_ptr();
        // SAFETY: both pointers are valid; rejection precedes reference construction.
        assert!(!unsafe { overhauled_core_jacobi_v1(p, p, 2) }.ok);
    }
}
