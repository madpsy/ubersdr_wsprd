# ONNX Runtime 1.31.1 release archives

Microsoft's official ONNX Runtime v1.31.1 release files
(github.com/microsoft/onnxruntime), unchanged, so a build needs no download
for the library it uses. Each is checked against its SHA-256 before use.

| File | SHA-256 |
|---|---|
| onnxruntime-linux-x64-1.31.1.tgz | c849e36a1ef3e22d4ff217b9d1ce4a3cf5b9467b975610913ae959ad5b16bdc9 |
| onnxruntime-linux-aarch64-1.31.1.tgz | 5317505e2da99be65f8e2775ba3c2afd6d2961fd78aba1bd8f56159f48820c78 |
| onnxruntime-win-x64-1.31.1.zip | 5869e26bb25314375f2d5ef1877e3ea06b1543d6c710e6e4a1ec2f7177ab4b2c |
| onnxruntime-osx-arm64-1.31.1.dylib.gz | 33c2ef8f4075c033b7ee0b9b8d60e03f93a889805dea0951296f048e3796db82 |

macOS (Apple Silicon) has no release archive with the library: onnxruntime-osx-arm64-1.31.1.dylib.gz is
libonnxruntime.dylib from Microsoft's NuGet package microsoft.ml.onnxruntime 1.31.1 (nuget.org, SHA-256
6871ccbc97f3d5bdb4095a1dcec33aa78d56f6ed8de5980ef5fa1d9f2e7c679a), unchanged and gzipped (the library itself:
SHA-256 2685dc296147c47b0dbd8e0615547b12fc0c445d158d1f374cbd0705d9626fdc, signed by Microsoft), as kiwi-offload's
krec keeps it.

MIT licence: LICENSE, copied from the archives.
