# Build tiers and module switches (phase 0.2)

`make` defaults to `BUILD_PROFILE=tiny`. Supported profiles are `tiny`, `standard`, and `full`; they select progressively larger module sets. Empty module directories do not produce objects. Existing packet-layout checks remain independent of the selected modules.

Override individual modules with `ENABLE_<module>=0|1`; slashes are written as underscores (`ENABLE_servers_stun=0`). `1` adds a module to the profile, and `0` removes it. Sources are discovered only in selected module directories, so excluded modules are not compiled or archived. `make modules` prints the resolved selection. `make install` installs only the archive generated from selected modules (and does not install an archive if no module sources are selected). Set `PREFIX` and optionally `DESTDIR` to choose the destination.

All generated files and temporary validation fixtures belong under `work/`. `make clean` clears generated build, verification, and temporary files there.

Examples:

```sh
make BUILD_PROFILE=tiny
make BUILD_PROFILE=standard ENABLE_security=0
make BUILD_PROFILE=full ENABLE_servers_stun=0
make modules BUILD_PROFILE=full
```

Profiles are build-time selections, not runtime role/security implementations. This phase does not add protocol, server, SDK, or network behavior.
