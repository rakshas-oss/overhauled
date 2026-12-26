// SPDX-License-Identifier: MIT
//! Pure lane selection for the broker's validated immutable CPU-group map.
//! A preferred NUMA node is an intent, not proof of page or CPU residency.

pub fn select_domain(nodes: &[u32], key: u64, preferred_node: Option<u32>) -> Option<usize> {
    if nodes.is_empty() {
        return None;
    }
    if let Some(preferred) = preferred_node {
        let matching = nodes.iter().filter(|&&id| id == preferred).count();
        if matching != 0 {
            let selected = (key % matching as u64) as usize;
            return nodes
                .iter()
                .enumerate()
                .filter(|(_, &id)| id == preferred)
                .nth(selected)
                .map(|(i, _)| i);
        }
    }
    Some((key % nodes.len() as u64) as usize)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn affinity_preferred_node_and_fallback() {
        let nodes = [2, 2, 7, 9, 2];
        assert_eq!(select_domain(&nodes, 2, Some(2)), Some(4));
        assert_eq!(select_domain(&nodes, 3, Some(2)), Some(0));
        assert_eq!(select_domain(&nodes, 3, Some(99)), Some(3));
        assert_eq!(select_domain(&nodes, 7, None), Some(2));
        assert_eq!(select_domain(&[], 0, None), None);
    }
}
