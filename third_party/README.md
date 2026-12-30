# Third-party code

| Folder | What | Version | Source |
| --- | --- | --- | --- |
| `googletest/` | GoogleTest, the framework of the C++ tests | 1.17.0 | https://github.com/google/googletest, tag `v1.17.0` |
| `spice_result_parser/` | SPICEResultParser, which reads the result files of HSPICE and other simulators. The agent of the Circuit Workbench uses it as a server of tools (MCP) | commit `c53253c4`; GPL 3.0, and MIT for what is left of its origin | https://github.com/Lang0722/SPICEResultParser, branch `feature/low-memory-reader`. It belongs to the owner of this repository |
| `workbench/` | What the Circuit Workbench is made of: VS Code, Electron, Node, Python, two compilers, npm modules | in [its README](workbench/README.md) | in its README |

Only what the build uses is kept. Of GoogleTest that is the top
`CMakeLists.txt`, `LICENSE`, and `googletest/` without its tests, samples and
docs. To update it, copy the same files from the new tag and change the version
here.

Of SPICEResultParser it is the package itself, as it is in its repository, and the two
licences. To update it, name the new commit here and in this command, which runs in
the top folder of this repository:

```
rm -r third_party/spice_result_parser && mkdir third_party/spice_result_parser
git -C /path/to/SPICEResultParser archive COMMIT src LICENSE LICENSE.MIT | tar -x -C third_party/spice_result_parser
```

The Python that runs it is in `workbench/`. If the new version needs other packages, or
newer ones, change `editors/workbench/make/python.txt` and run `editors/workbench/vendor.sh`.
