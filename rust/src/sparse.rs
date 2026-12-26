// SPDX-License-Identifier: MIT
//! Canonical compressed sparse row validation; bounded and allocation-free.

pub const MAX_ROWS: usize = 1 << 20;
pub const MAX_NONZEROS: usize = 1 << 26;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u8)]
pub enum Status {
    Ok = 0,
    InvalidArgument = 1,
    InvalidStructure = 2,
    SizeMismatch = 3,
    NumericOverflow = 4,
}

pub struct Csr<'a> {
    pub rows: usize,
    pub columns: usize,
    pub offsets: &'a [usize],
    pub indices: &'a [u32],
    pub values: &'a [f64],
}

pub fn validate(matrix: &Csr<'_>, symmetric: bool, tolerance: f64) -> Status {
    let rows = matrix.rows;
    let columns = matrix.columns;
    let nz = matrix.values.len();
    if rows == 0
        || columns == 0
        || rows > MAX_ROWS
        || columns > MAX_ROWS
        || nz > MAX_NONZEROS
        || matrix.offsets.len() != rows + 1
        || matrix.indices.len() != nz
        || (symmetric
            && (rows != columns || !tolerance.is_finite() || tolerance <= 0.0 || tolerance >= 1.0))
    {
        return Status::InvalidArgument;
    }
    if matrix.offsets[0] != 0 || matrix.offsets[rows] != nz {
        return Status::InvalidStructure;
    }
    for range in matrix.offsets.windows(2) {
        let first = range[0];
        let last = range[1];
        if first > last || last > nz {
            return Status::InvalidStructure;
        }
        let indices = &matrix.indices[first..last];
        if indices.iter().any(|&c| c as usize >= columns)
            || indices.windows(2).any(|p| p[0] >= p[1])
            || matrix.values[first..last].iter().any(|v| !v.is_finite())
        {
            return Status::InvalidStructure;
        }
    }
    if symmetric {
        for row in 0..rows {
            for i in matrix.offsets[row]..matrix.offsets[row + 1] {
                let col = matrix.indices[i] as usize;
                let start = matrix.offsets[col];
                let end = matrix.offsets[col + 1];
                let Ok(transpose) = matrix.indices[start..end].binary_search(&(row as u32))
                else {
                    return Status::InvalidStructure;
                };
                let left = matrix.values[i];
                let right = matrix.values[start + transpose];
                let scale = left.abs().max(right.abs()).max(1.0);
                if (left - right).abs() > tolerance * scale {
                    return Status::InvalidStructure;
                }
            }
        }
    }
    Status::Ok
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn malformed_and_asymmetric_csr() {
        let mut matrix = Csr {
            rows: 2,
            columns: 2,
            offsets: &[0, 2, 4],
            indices: &[0, 1, 0, 1],
            values: &[2.0, 1.0, 1.0, 3.0],
        };
        assert_eq!(validate(&matrix, true, 1e-12), Status::Ok);
        matrix.values = &[2.0, 1.0, 2.0, 3.0];
        assert_eq!(validate(&matrix, true, 1e-12), Status::InvalidStructure);
        assert_eq!(validate(&matrix, false, 1e-12), Status::Ok);
        matrix.indices = &[0, 0, 0, 1];
        assert_eq!(validate(&matrix, false, 1e-12), Status::InvalidStructure);
        matrix.offsets = &[0, 5, 4];
        assert_eq!(validate(&matrix, false, 1e-12), Status::InvalidStructure);
    }
}
