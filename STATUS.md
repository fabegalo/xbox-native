# xbox-native

The local library supports read-only identification of standalone XBEs, extracted games and uncompressed XDVDFS images. Inspection checks the certificate and section extents and reads metadata directly from the source. It does not authenticate executables or prepare them for execution.

The system reader follows FATX cluster chains on the retail system partition of standalone QCOW2 v3 disks. It reads the active mapping only. Backing files, compressed clusters, encrypted disks and incompatible features are unsupported.

**Next milestone** — Require complete instruction translation and verifiable control flow on independent XBEs before adopting a backend. A generated function count alone is insufficient. Use the executable SHA-256 from `identify` together with separate identities for dependencies, tools and runtime contracts before reusing any output.

The original dashboard, gameplay and performance remain unverified on all platforms.
