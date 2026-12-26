# Protocol study and implementation history

The reference studied for Joymax protocol behavior is:

- ISRORCert, DummkopfOfHachtenduden
- https://github.com/DummkopfOfHachtenduden/ISRORCert
- Revision 7b8eaf9f710e8bea5dd8b3addbcf7de543754016

The first local version imported parts of that project. Version 1.1 removes those source files and replaces the inherited models, serialization, dispatch, and security codec with newly written code under `SroExtCert`. The reference was studied, so this is not represented as a clean-room implementation.

The remaining shared details are interoperability facts: operation numbers, fixed field order and sizes, section markers, handshake transformations, the count-byte sequence, and Joymax's integrity-polynomial deviations. The large reference CRC table is not embedded; the new code computes residues from standard CRC-32 plus 38 protocol-specific numeric polynomial values.

Blowfish is supplied by `BouncyCastle.Cryptography`, an explicit NuGet dependency with its own license. No Blowfish implementation or S-box table was copied from ISRORCert. See `THIRD-PARTY-NOTICES.md`.

Behavior has been compared in both directions with the first working binary through encrypted connections and static certificate-field comparisons. That earlier compiled binary is retained only as an ignored local test baseline, not as application source or a runtime dependency.
