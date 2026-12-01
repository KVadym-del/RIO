# RIO — Rhapsody IO

Fast whole-file I/O for Windows and Linux.

- **Reads** choose a strategy by file size and access pattern: buffered, chunked, copy-on-write
  mapping, or **IoRing** / **io_uring** with optional unbuffered I/O. Batches share one ring.
- **Writes**: in-place or atomic (temporary + rename), optionally durable; streaming `FileWriter`,
  thread-safe `FileReader`.
- **C++23** API (`<RIO/RIO.hpp>`) and a **stable C ABI** (`<RIO/rio.h>`) for bindings.
- No required dependencies; liburing (Linux) and mimalloc are optional.

## Building

Needs CMake 3.25+ and a C++23 compiler (MSVC 19.36+ / clang-cl 17+, GCC 13+ / Clang 17+).

```sh
cmake --preset windows-all            # or linux-all
cmake --build out/build/windows-all --config Release
cmake --install out/build/windows-all --config Release
```

| Preset               | Produces |
|----------------------|----------|
| `*-static`           | Static library, static runtime |
| `*-shared`           | Shared library, shared runtime |
| `*-shared-portable`  | Self-contained shared library (runtime linked in); best for bindings |
| `*-all`              | Both libraries |

| Option               | Default | Effect |
|----------------------|---------|--------|
| `RIO_BUILD_STATIC`   | `ON`    | Build `RIO::Static` |
| `RIO_BUILD_SHARED`   | `ON`    | Build `RIO::Shared` |
| `RIO_STATIC_RUNTIME` | `OFF`   | Link the C/C++ runtime statically |
| `RIO_WITH_IORING`    | `ON`    | Windows: IoRing |
| `RIO_WITH_LIBURING`  | `ON`    | Linux: io_uring via liburing |
| `RIO_LIBURING_STATIC`| `OFF`   | Linux: link `liburing.a` |
| `RIO_USE_MIMALLOC`   | `OFF`   | Allocate I/O buffers with mimalloc |
| `RIO_USE_VCPKG`      | `ON` if `VCPKG_ROOT` is set | Get liburing / mimalloc from vcpkg |

With `VCPKG_ROOT` set, vcpkg installs only the dependencies the options enable. Without it, install
`liburing-dev` / `liburing-devel` on Linux.

## Using it

### CMake

```cmake
find_package(RIO CONFIG REQUIRED)
target_link_libraries(app PRIVATE RIO::RIO)    # or RIO::Static / RIO::Shared
```

`add_subdirectory(RIO)` gives the same targets. Without CMake, use pkg-config (`rio` or
`rio-static`); define `RIO_STATIC_DEFINE` when linking the static library by hand.

### vcpkg

This repository is its own vcpkg registry. In your `vcpkg-configuration.json`:

```json
"registries": [
  {
    "kind": "git",
    "repository": "https://github.com/KVadym-del/RIO",
    "baseline": "<commit>",
    "packages": [ "rio" ]
  }
]
```

Then add `"rio"` (optionally with `"features": [ "mimalloc" ]`) to `vcpkg.json`. The triplet picks
static or shared.

### C++

```cpp
#include <RIO/RIO.hpp>

auto file{ RIO::read("level.bin") };                  // RIO::Result<RIO::FileData>
if (!file) { log(file.error().to_string()); return; }
use(file->bytes());                                    // std::span<std::byte>

auto files{ RIO::read({ "a.bin", "b.bin" }) };        // one result per path
RIO::write_atomic("save.json", text, { .durable = true });

auto writer{ RIO::FileWriter::create("out.pak") };    // temporary until commit()
writer->append(data); writer->commit();
```

### C

```c
#include <RIO/rio.h>

rio_file_data* data = NULL;
if (rio_read("level.bin", NULL, &data) != RIO_OK) {
    fprintf(stderr, "%s\n", rio_last_error_message());
    return;
}
use(rio_file_data_bytes(data), rio_file_data_size(data));
rio_file_data_free(data);
```

The C ABI uses only fixed-width integers and opaque handles, never throws, takes UTF-8 paths, and
its option structs start with `struct_size` so they can grow without breaking callers.

## Runtime

- `RIO_DISABLE_IO_RING=1` turns IoRing / io_uring off.
- Silent by default; `RIO::set_log_callback` / `rio_set_log_callback` receive warnings.
- IoRing is resolved at runtime, so binaries still run on Windows 10.

## License

Zlib. See [LICENSE.txt](LICENSE.txt).
