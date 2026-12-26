# Overhauled package publishing

This guide distinguishes a published GitHub source release from independent package-manager channels. The latest stable GitHub Release is [v1.21.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.21.0) (2026-12-25); CMake, Conan and root vcpkg metadata are 1.22.0 for the Rust migration preview; [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) is published as a prerelease, without manually attached binary assets. GitHub provides generated source archives; no manually attached binary assets were listed at the 2026-12-25 verification. External package-manager channels remain separate.

## Current distribution status

| Channel | Current state | Package |
|---|---|---|
| GitHub Releases | v1.21.0 stable (2026-12-25); [v1.22.0](https://github.com/rakshas-oss/overhauled/releases/tag/v1.22.0) prerelease (2026-12-26) | Tag/source archives; no binary upload implied |
| CMake package | Project version 1.22.0 (preview source) | OverhauledTensorRuntime |
| Conan | Recipe version 1.22.0 (preview source; no remote upload claimed) | nvlink_placement/1.22.0 (recipe) |
| Root vcpkg manifest | Version 1.22.0 (preview source); registry port remains separate | nvlink-placement |
| vcpkg Git registry | Port and baseline remain pinned to verified 1.6.0 archive; no preview registry update prepared | nvlink-placement |
| Homebrew | Formula remains pinned to verified 1.6.0 source archive; no dedicated maintained tap | nvlink-placement |
| Conan Center Index | Not submitted; review and CLA required | nvlink_placement |
| Debian/RPM | CPack can generate local packages on Linux; no hosted apt/dnf repository | OverhauledTensorRuntime |

The stable v1.21.0 GitHub Release has synchronized source metadata. The 1.22.0 preview keeps the existing package defaults; it does not publish the internal Rust crate (0.1.0, `publish = false`). This does not publish the package to a Conan remote, vcpkg registry, Homebrew, Debian/RPM repository or another package channel. Keep external packages unadvertised until their own source checksums and consumer validation are complete.

The vcpkg registry port and Homebrew formula remain pinned to this verified archive:

- Source: https://github.com/rakshas-oss/overhauled/archive/refs/tags/1.6.0.tar.gz
- SHA512 (vcpkg): bc809690c6cb092da7c84f53a06a40899a227b5ad1ffb08b6d4dac3965a6e12219509b05badd2e3cc44e3d006c41464a0e9044f49bcbc7dc33628dcd22437311
- SHA256 (Homebrew): 399d29709086482db582de3ad4ecb1f1312925f415b238a036878e1f9863881d

## vcpkg Git registry

The repository-hosted registry is independent of the root vcpkg manifest. The current registry port and baseline remain pinned to the last verified 1.6.0 archive. The v1.21.0 GitHub tag and 1.22.0 preview metadata do not change or publish that registry port.

A consumer's vcpkg-configuration.json should pin the registry to an immutable commit containing the port and version database. Do not substitute the main branch as a reproducible baseline. The registry port intentionally builds CPU-only and does not enable CUDA, TensorRT, Wasmtime or optional OpenSSL handoff.

For a future registry update, use the synchronized immutable v1.21.0 tag. Run the .github/workflows/release-source-digests.yml workflow with that exact release_tag and preserve the generated SHA512/SHA256 values.
2. Validate the revised port and versions database on clean CPU-only consumer builds before publishing the registry update.
3. Verify the vcpkg port's CMake export/relocation layout and build an installed downstream consumer.
4. Update the port file, version database and baseline together in a separate reviewed change; never reuse the 1.6.0 checksum.

## Homebrew

The checked-in formula remains pinned to the immutable 1.6.0 source archive and its verified digest. The native macOS broker/allocator CI now builds and passes; however, Homebrew consumer installation validation remains a separate gate. Although v1.21.0 is tagged, do not update the formula until the exact source archive SHA256 is verified and the formula passes a clean macOS consumer install.

There is no dedicated maintained third-party tap or Homebrew Core acceptance. A checked-in formula does not mean it is published in a tap.

## Conan

The published-source Conan 2 recipe has version 1.21.0. Validate it with:

~~~sh
conan profile detect --force
conan create . --build=missing
~~~

No Conan remote upload is claimed. Configure the intended remote and credentials separately; publish the v1.21.0 package only after local package validation and approval for that remote. Conan Center Index submission is separate and requires its own review and contributor agreement.

## Debian and RPM

The CMake project enables CPack DEB/RPM generators on Linux. Build local packages with:

~~~sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_BROKER=ON -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=ON \
  -DENABLE_CUDA=OFF -DENABLE_TENSORRT=OFF \
  -DENABLE_WASM_RUNTIME=OFF -DENABLE_WASM_HANDOFF=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cpack --config build/CPackConfig.cmake -G DEB -B packages
cpack --config build/CPackConfig.cmake -G RPM -B packages
~~~

These are local artifacts, not indexed apt/dnf repositories. Hosted repositories require signed metadata, publication infrastructure and maintenance.

## Security and release boundaries

- Package-manager validation defaults to CPU-only and does not establish physical NVLink, CUDA, TensorRT or Ethos-U85 functionality.
- Windows/MSVC and macOS now have dedicated native broker/allocator CI. This qualifies those backends in their native workflow; it does not publish platform packages or replace downstream consumer validation.
- No package registry credentials belong in source control. Use each registry's secrets, API tokens or trusted-publishing mechanisms.
- Do not advertise a package as published until it appears in the registry and a clean consumer installation succeeds.
