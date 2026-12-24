# Workflow syntax validation

Before pushing workflow changes, install [actionlint 1.7.10](https://github.com/rhysd/actionlint/releases/tag/v1.7.10) and [ShellCheck](https://www.shellcheck.net/) on PATH and run from the repository root:

```sh
bash tools/check_workflow_syntax.sh
```

This fail-closed check validates every GitHub Actions workflow, including YAML structure, workflow expressions, runner labels, job dependencies, and the supported shell scripts embedded in steps. It reports file and line diagnostics. It does not execute workflows, automatically rewrite files, or disable build/test coverage.

The independent **Workflow syntax validation** workflow runs when workflow files, the actionlint configuration, or the validation script change on a pull request to main or a push to main. This lets it diagnose another workflow even when that workflow's YAML prevents its own jobs from starting. The local command is the pre-push option; the independent CI job does not itself enforce branch protection or serialize other workflows. The `nvenc` and `nvlink` custom labels are declared only for linting, not for provisioning or dispatching hardware runners.

Fix any reported errors and rerun validation before submitting. A passing syntax check does not establish successful compilation, runtime behavior, or hardware qualification.
