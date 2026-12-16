# Third-party code

| Folder | What | Version | Source |
| --- | --- | --- | --- |
| `googletest/` | GoogleTest, the framework of the C++ tests | 1.17.0 | https://github.com/google/googletest, tag `v1.17.0` |

Only what the build uses is kept: the top `CMakeLists.txt`, `LICENSE`, and
`googletest/` without its tests, samples and docs. To update, copy the same
files from the new tag and change the version here.
