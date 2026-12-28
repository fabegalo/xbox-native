# xbox-native

The local library supports read-only identification of standalone XBEs, extracted games and uncompressed XDVDFS images. Inspection checks the certificate and section extents and reads metadata directly from the source. It does not authenticate executables or prepare them for execution.

**Next milestone** — Evaluate generic offline preparation across independent XBE inputs before adopting a backend. Use the executable SHA-256 from `identify` together with separate identities for dependencies, tools and runtime contracts before reusing any output.

The original dashboard, gameplay and performance remain unverified on all platforms.
