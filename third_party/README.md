# Third-party code

| Folder | What | Version | Source |
| --- | --- | --- | --- |
| `googletest/` | GoogleTest, the framework of the C++ tests | 1.17.0 | https://github.com/google/googletest, tag `v1.17.0` |
| `workbench/` | What the Circuit Workbench is made of: VS Code, Electron, Node, two compilers, npm modules | in [its README](workbench/README.md) | in its README |

Only what the build uses is kept. Of GoogleTest that is the top
`CMakeLists.txt`, `LICENSE`, and `googletest/` without its tests, samples and
docs. To update it, copy the same files from the new tag and change the version
here.
