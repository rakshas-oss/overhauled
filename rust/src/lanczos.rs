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
                let t =
                    (if tau >= 0.0 { 1.0 } else { -1.0 }) / (tau.abs() + (1.0 + tau * tau).sqrt());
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

/// Native precision callbacks preserve the platform's existing long-double
/// dot product and checked sparse matrix-vector multiplication.
type Dot = unsafe extern "C" fn(*const f64, *const f64, usize) -> f64;
type Spmv = unsafe extern "C" fn(*const std::ffi::c_void, *const f64, usize, *mut f64) -> u8;
const MAX_BASIS_ELEMENTS: usize = 1 << 22;

#[repr(C)]
pub struct LanczosBuffers {
    pub basis: *mut f64,
    pub work: *mut f64,
    pub alpha: *mut f64,
    pub beta: *mut f64,
    pub tridiagonal: *mut f64,
    pub eigenvectors: *mut f64,
    pub output: *mut f64,
}

#[repr(C)]
pub struct LanczosOutcome {
    pub eigenvalue: f64,
    pub residual_norm: f64,
    pub iterations: usize,
    pub converged: bool,
    pub status: u8,
}

impl LanczosOutcome {
    fn failure(status: u8) -> Self {
        Self {
            eigenvalue: 0.0,
            residual_norm: 0.0,
            iterations: 0,
            converged: false,
            status,
        }
    }
}

fn stable_norm(values: &[f64]) -> f64 {
    let mut scale: f64 = 0.0;
    let mut sum: f64 = 1.0;
    for v in values {
        let value = v.abs();
        if value == 0.0 {
            continue;
        }
        if scale < value {
            let ratio = scale / value;
            sum = 1.0 + sum * ratio * ratio;
            scale = value;
        } else {
            let ratio = value / scale;
            sum += ratio * ratio;
        }
    }
    if scale == 0.0 {
        0.0
    } else {
        scale * sum.sqrt()
    }
}

fn next_random(state: &mut u64) -> u64 {
    *state ^= *state >> 12;
    *state ^= *state << 25;
    *state ^= *state >> 27;
    state.wrapping_mul(2685821657736338717)
}

/// # Safety
/// Pointer ranges must cover the specified extents, be exclusive and be
/// disjoint from the context and its matrix. Dot must only read its inputs.
/// A successful SpMV must initialize its entire output; both callbacks must
/// finish synchronously, respect their bounds and never unwind across the ABI.
/// The native caller validates the symmetric matrix and actual capacities first.
#[no_mangle]
pub unsafe extern "C" fn overhauled_core_lanczos_v1(
    buffers: LanczosBuffers,
    rows: usize,
    max_iterations: usize,
    tolerance: f64,
    seed: u64,
    context: *const std::ffi::c_void,
    dot: Option<Dot>,
    spmv: Option<Spmv>,
) -> LanczosOutcome {
    use crate::sparse::Status;
    let invalid = || LanczosOutcome::failure(Status::InvalidArgument as u8);
    let overflow = || LanczosOutcome::failure(Status::NumericOverflow as u8);
    let (Some(dot), Some(spmv)) = (dot, spmv) else {
        return invalid();
    };
    if rows == 0
        || rows > crate::sparse::MAX_ROWS
        || max_iterations == 0
        || max_iterations > MAX_ITERATIONS
        || !tolerance.is_finite()
        || tolerance <= 0.0
        || tolerance >= 1.0
        || seed == 0
        || context.is_null()
    {
        return invalid();
    }
    let Some(basis_len) = rows.checked_mul(max_iterations) else {
        return invalid();
    };
    if basis_len > MAX_BASIS_ELEMENTS {
        return invalid();
    }
    let square = max_iterations * max_iterations;
    let ranges = [
        (buffers.basis, basis_len),
        (buffers.work, rows),
        (buffers.alpha, max_iterations),
        (buffers.beta, max_iterations),
        (buffers.tridiagonal, square),
        (buffers.eigenvectors, square),
        (buffers.output, rows),
    ];
    for &(p, len) in &ranges {
        if !crate::portable_ffi::valid(p, len) {
            return invalid();
        }
    }
    for (i, &(a, len_a)) in ranges.iter().enumerate() {
        let a = a as usize;
        let end_a = a + len_a * std::mem::size_of::<f64>();
        for &(b, len_b) in &ranges[i + 1..] {
            let b = b as usize;
            let end_b = b + len_b * std::mem::size_of::<f64>();
            if a < end_b && b < end_a {
                return invalid();
            }
        }
    }
    // SAFETY: the caller provides valid exclusive allocations. Bounds and
    // overlap were checked above; uninitialized workspace stays MaybeUninit.
    let [basis, work, alpha, beta, tridiagonal, vectors, output] = ranges.map(|(p, len)| unsafe {
        std::slice::from_raw_parts_mut(p.cast::<MaybeUninit<f64>>(), len)
    });
    let mut random_state = seed;
    for value in &mut basis[..rows] {
        let bits = next_random(&mut random_state);
        value.write(((bits >> 11) & ((1 << 53) - 1)) as f64 / 4503599627370496.0 - 1.0);
    }
    // SAFETY: the seed vector has been completely initialized.
    let q = unsafe { std::slice::from_raw_parts_mut(basis.as_mut_ptr().cast::<f64>(), rows) };
    let q_norm = stable_norm(q);
    if q_norm <= 0.0 || !q_norm.is_finite() {
        return overflow();
    }
    for v in q {
        *v /= q_norm;
    }
    let mut used = 0;
    let mut tail_beta = 0.0;
    for iteration in 0..max_iterations {
        let prefix_len = (iteration + 1) * rows;
        let (initialized, remaining) = basis.split_at_mut(prefix_len);
        // SAFETY: the initial vector is written above; later vectors are
        // written at the end of each preceding iteration.
        let initialized =
            unsafe { std::slice::from_raw_parts(initialized.as_ptr().cast::<f64>(), prefix_len) };
        let q = &initialized[iteration * rows..];
        // SAFETY: q is initialized and work has rows writable elements.
        let status = unsafe { spmv(context, q.as_ptr(), rows, work.as_mut_ptr().cast()) };
        if status != Status::Ok as u8 {
            return LanczosOutcome::failure(status);
        }
        // SAFETY: successful SpMV initialized every element and is finished.
        let work = unsafe { std::slice::from_raw_parts_mut(work.as_mut_ptr().cast::<f64>(), rows) };
        // SAFETY: inputs are initialized, disjoint, and live during the call.
        let a = unsafe { dot(q.as_ptr(), work.as_ptr(), rows) };
        if !a.is_finite() {
            return overflow();
        }
        alpha[iteration].write(a);
        for (w, &v) in work.iter_mut().zip(q) {
            *w -= a * v;
        }
        if iteration != 0 {
            // SAFETY: the preceding iteration computed beta.
            let b = unsafe { beta[iteration - 1].assume_init() };
            let previous = &initialized[(iteration - 1) * rows..iteration * rows];
            for (w, &v) in work.iter_mut().zip(previous) {
                *w -= b * v;
            }
        }
        for _ in 0..2 {
            for vector in initialized.chunks_exact(rows) {
                // SAFETY: the current basis prefix and work are initialized.
                let projection = unsafe { dot(vector.as_ptr(), work.as_ptr(), rows) };
                if !projection.is_finite() {
                    return overflow();
                }
                for (w, &v) in work.iter_mut().zip(vector) {
                    *w -= projection * v;
                }
            }
        }
        tail_beta = stable_norm(work);
        if !tail_beta.is_finite() {
            return overflow();
        }
        beta[iteration].write(tail_beta);
        used = iteration + 1;
        let breakdown = 64.0 * f64::EPSILON * a.abs().max(1.0);
        if tail_beta <= breakdown || used == max_iterations {
            break;
        }
        for (next, &w) in remaining[..rows].iter_mut().zip(work.iter()) {
            next.write(w / tail_beta);
        }
    }
    let m = used;
    tridiagonal.fill(MaybeUninit::new(0.0));
    // SAFETY: the entire projected matrix is now initialized.
    let tri =
        unsafe { std::slice::from_raw_parts_mut(tridiagonal.as_mut_ptr().cast::<f64>(), square) };
    for i in 0..m {
        // SAFETY: alpha and beta entries below used were written in the recurrence.
        tri[i * m + i] = unsafe { alpha[i].assume_init() };
        if i + 1 < m {
            let b = unsafe { beta[i].assume_init() };
            tri[i * m + i + 1] = b;
            tri[(i + 1) * m + i] = b;
        }
    }
    let Some((ritz, index)) = jacobi_largest(&mut tri[..m * m], &mut vectors[..m * m], m) else {
        return overflow();
    };
    output.fill(MaybeUninit::new(0.0));
    // SAFETY: Jacobi initialized the projected vectors and the loop initialized
    // the first m basis vectors. The result output was initialized above.
    let vectors = unsafe { std::slice::from_raw_parts(vectors.as_ptr().cast::<f64>(), m * m) };
    let basis = unsafe { std::slice::from_raw_parts(basis.as_ptr().cast::<f64>(), m * rows) };
    let output = unsafe { std::slice::from_raw_parts_mut(output.as_mut_ptr().cast::<f64>(), rows) };
    for (basis_index, vector) in basis.chunks_exact(rows).enumerate() {
        let coefficient = vectors[basis_index * m + index];
        for (o, &v) in output.iter_mut().zip(vector) {
            *o += coefficient * v;
        }
    }
    let result_norm = stable_norm(output);
    if result_norm <= 0.0 || !result_norm.is_finite() {
        return overflow();
    }
    for v in output {
        *v /= result_norm;
    }
    let residual_norm = tail_beta * vectors[(m - 1) * m + index].abs();
    LanczosOutcome {
        eigenvalue: ritz,
        residual_norm,
        iterations: used,
        converged: residual_norm <= tolerance * ritz.abs().max(1.0),
        status: Status::Ok as u8,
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

    unsafe extern "C" fn test_dot(lhs: *const f64, rhs: *const f64, n: usize) -> f64 {
        // SAFETY: solver supplies initialized input slices.
        let lhs = unsafe { std::slice::from_raw_parts(lhs, n) };
        let rhs = unsafe { std::slice::from_raw_parts(rhs, n) };
        lhs.iter().zip(rhs).map(|(&a, &b)| a * b).sum()
    }

    unsafe extern "C" fn diagonal_spmv(
        ctx: *const std::ffi::c_void,
        input: *const f64,
        n: usize,
        out: *mut f64,
    ) -> u8 {
        // SAFETY: test context points to n diagonal values; solver supplies
        // initialized input and disjoint writable output.
        let diagonal = unsafe { std::slice::from_raw_parts(ctx.cast::<f64>(), n) };
        let input = unsafe { std::slice::from_raw_parts(input, n) };
        for (i, (&a, &b)) in diagonal.iter().zip(input).enumerate() {
            unsafe { out.add(i).write(a * b) };
        }
        0
    }

    #[test]
    fn full_lanczos_with_uninitialized_caller_workspace() {
        let diagonal = [1.0_f64, 2.0, 5.0];
        let mut basis = [MaybeUninit::<f64>::uninit(); 9];
        let mut work = [MaybeUninit::<f64>::uninit(); 3];
        let mut alpha = [MaybeUninit::<f64>::uninit(); 3];
        let mut beta = [MaybeUninit::<f64>::uninit(); 3];
        let mut tri = [MaybeUninit::<f64>::uninit(); 9];
        let mut vectors = [MaybeUninit::<f64>::uninit(); 9];
        let mut out = [MaybeUninit::<f64>::uninit(); 3];
        let buffers = LanczosBuffers {
            basis: basis.as_mut_ptr().cast(),
            work: work.as_mut_ptr().cast(),
            alpha: alpha.as_mut_ptr().cast(),
            beta: beta.as_mut_ptr().cast(),
            tridiagonal: tri.as_mut_ptr().cast(),
            eigenvectors: vectors.as_mut_ptr().cast(),
            output: out.as_mut_ptr().cast(),
        };
        // SAFETY: all caller workspaces are correctly sized, disjoint and live.
        let result = unsafe {
            overhauled_core_lanczos_v1(
                buffers,
                3,
                3,
                1e-10,
                7,
                diagonal.as_ptr().cast(),
                Some(test_dot),
                Some(diagonal_spmv),
            )
        };
        assert_eq!(result.status, 0);
        assert!(result.converged);
        assert!((result.eigenvalue - 5.0).abs() < 1e-10);
        // SAFETY: successful solver fully initialized the output.
        let out = out.map(|v| unsafe { v.assume_init() });
        assert!(out[0].abs() < 1e-10 && out[1].abs() < 1e-10);
        assert!((out[2].abs() - 1.0).abs() < 1e-10);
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
