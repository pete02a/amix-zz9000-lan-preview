# ZZ9000 Ethernet for AMIX — source preview

This preview contains two source snapshots of the polling STREAMS/DLPI
Ethernet driver for AMIX 1.1.2: [Zorro II](z2/) and [Zorro III](z3/).
Use the directory that matches your test configuration. This is a review
snapshot, not an official AMIX package or a ready-to-install system image.

**Development disclosure:** OpenAI Codex assisted with coding, debugging,
tests and documentation for this AMIX port. The underlying driver derives
from the MIT-licensed zz9000eth and Jussi Alanärä's z3660eth work. Original
credits and license notices are retained in each snapshot.

## Hardware status

Both variants were tested on physical hardware in the original development
project. The Zorro III test used an Amiga 3000 (ECS), CyberStorm MkII/68040,
ZZ9000 firmware 2.9.1 (Zorro III non-AGA) and AMIX 1.1.2. DHCP, SSH and
a 32 MiB file round trip with matching SHA-256 hashes passed. These are
prior hardware results, not a fresh hardware run of this preview.

## Review and build

From either directory, run `make test` with a host C compiler, GNU Make
and Python 3. The host checks cover selected mapping, TX, ioctl and error
accounting logic; they are not a kernel or bus simulation.

To build for AMIX, supply a compatible generated **k46 DLM kit** and put
the AMIX cross compiler on PATH. The reference compiler was
GCC 2.7.2.3/binutils 2.8.1 from
[jusii/gcc-cross-amix](https://github.com/jusii/gcc-cross-amix).

```sh
make module KIT=/absolute/path/to/generated/k46-kit
make userland CROSS=m68k-cbm-sysv4-
```

The module lands at `module/build/k46/mod.d/zz9000eth`; the user tools at
`build/tools/`. The kit and stock AMIX headers are not included. This
preview does not include the private boot composer or registry patches;
it is not a self-contained installation kit.

Use separate test media with a known-good boot option. The local test
integration reserved character major **58** for `zz9000eth` (`zz0`); this
is not an official AMIX assignment. Check for conflicts before registering
it. Start with `io=0` (no active Ethernet I/O); only enable live I/O on the
intended hardware. Keep the existing boot generation intact for rollback.

Feedback on Zorro III AutoConfig mapping (manufacturer `6d6e`, product
`04`), MMIO access widths and AMIX DLM integration is especially welcome.
Please redact addresses and identifiers from any logs you share.
