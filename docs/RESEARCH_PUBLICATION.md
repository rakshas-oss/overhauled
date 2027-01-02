# Open-science research publication

- **Research program, all-versions DOI:** [10.5281/zenodo.25182194](https://doi.org/10.5281/zenodo.25182194)
- **Latest version DOI:** [10.5281/zenodo.25901301](https://doi.org/10.5281/zenodo.25901301)
- **Author:** Aditya Muralidhar
- **Published version:** 1.3, 2 January 2027 (UTC)

## Publications and version history

| Publication | Exact published version | Earlier / all-versions DOI |
| --- | --- | --- |
| Deterministic chaos-assisted scheduling, distributed observation to computation, and governed autonomous infrastructure | v1.3 · [10.5281/zenodo.25901301](https://doi.org/10.5281/zenodo.25901301) | v1.2 [10.5281/zenodo.25617431](https://doi.org/10.5281/zenodo.25617431); original record [10.5281/zenodo.25182195](https://doi.org/10.5281/zenodo.25182195); all versions [10.5281/zenodo.25182194](https://doi.org/10.5281/zenodo.25182194) |
| Architectural Review and Reproducibility Assessment of the Rakshas-OSS Research Program | v1.2 · [10.5281/zenodo.25901346](https://doi.org/10.5281/zenodo.25901346) | v1.1 [10.5281/zenodo.25617446](https://doi.org/10.5281/zenodo.25617446); v1.0 [10.5281/zenodo.25461150](https://doi.org/10.5281/zenodo.25461150); all versions [10.5281/zenodo.25461149](https://doi.org/10.5281/zenodo.25461149) |
| The Conductor and the Fault Lines: A Security Assessment of Networked Computing, Quality of Service, and Industrial Control Boundaries | v1.1 · [10.5281/zenodo.25901357](https://doi.org/10.5281/zenodo.25901357) | v1.0 [10.5281/zenodo.25621517](https://doi.org/10.5281/zenodo.25621517); all versions [10.5281/zenodo.25621516](https://doi.org/10.5281/zenodo.25621516) |

All three current editions were published 2 January 2027 under CC BY 4.0. Their previous editions (25 December 2026) and earlier historical records remain independently citable. The new editions include source-pinned addenda; they do not replace historical evidence. These are scholarly research records, not software release identifiers.

## Relationship to this repository

Overhauled contributes the broker and execution tier, bounded worker admission, CPU/NUMA placement and verification boundaries, Math Fabric sparse numerical execution, and eligible GPU/NPU adapters. The publication distinguishes capability-gated implementations from physical hardware qualification and measured performance claims.

## January 2027 source update

The 2 January 2027 addenda pin [development source](https://github.com/rakshas-oss/Overhauled/commit/834e41ee81632595884ecd1d98285e1e6f8daf05) separately from [v1.22.0](https://github.com/rakshas-oss/Overhauled/releases/tag/v1.22.0). The merged opt-in numerical worker profiles distinguish CPU and CUDA FP64 execution and verify final residuals. C++ remains the default; Rust is an experimental migration preview. These source changes do not establish physical GPU qualification or measured speedup.

The addenda record source and CI evidence, not independent replication, a new empirical benchmark or deployment certification.

## Research program

The publication develops three related but separable research areas:

1. Deterministic chaos-assisted scheduling in heterogeneous distributed systems.
2. Distributed observation-to-computation and sparse numerical analysis.
3. Governed autonomous infrastructure and security intelligence.

It connects these areas through bounded execution, explicit authority, truthful telemetry, failure containment, and reproducible experimentation.

## Evidence and limitations

The DOI identifies a research synthesis and experimental framework, not a claim that every proposed integration is complete or independently validated. Implementation descriptions must be read alongside the repository's release documentation and tests. Performance claims require workload-specific benchmarks; hardware capability declarations are not physical qualification; proposed distributed paths are not proof of a complete distributed runtime; and security intelligence does not grant authorization to assess a target.

The manuscript distinguishes implemented foundations, proposed integrations, and evidence-gated questions. Follow-up publications should report pinned source revisions, dataset digests, complete experiment methods, hardware/software environments, negative results, and reproducibility artifacts.

## Citation

- Muralidhar, A. (2027). *Deterministic chaos-assisted scheduling, distributed observation to computation, and governed autonomous infrastructure.* Version 1.3. Zenodo. [10.5281/zenodo.25901301](https://doi.org/10.5281/zenodo.25901301).
- Muralidhar, A. (2027). *Architectural Review and Reproducibility Assessment of the Rakshas-OSS Research Program*. Version 1.2. Zenodo. [10.5281/zenodo.25901346](https://doi.org/10.5281/zenodo.25901346).
- Muralidhar, A. (2027). *The Conductor and the Fault Lines: A Security Assessment of Networked Computing, Quality of Service, and Industrial Control Boundaries*. Version 1.1. Zenodo. [10.5281/zenodo.25901357](https://doi.org/10.5281/zenodo.25901357).

Cite the exact version DOI for reproducibility; use the all-versions DOI when referring to the evolving work. The security paper is an author-prepared, read-only threat model and defensive research agenda, not a certified audit, live industrial assessment, or vulnerability disclosure.

The repository-root [CITATION.cff](../CITATION.cff) identifies the software separately and supplies the research program as the preferred scholarly citation.
