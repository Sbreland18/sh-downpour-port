# runtime/kernel

Xbox 360 OS shims: xboxkrnl.exe (364 imports) and xam.xex (322 imports), both v2.0.2099.0.
Also covers the 4 GB guest memory (image at 0x82000000), threads/TLS (64 slots), and the VFS
(`game:\`, `cache:\`, `d:\`).

Per CLAUDE.md §2, every unimplemented call logs its ordinal/name, arguments and `ctx.lr`.
No silent stubs.
