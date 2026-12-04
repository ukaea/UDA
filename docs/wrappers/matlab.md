---
layout: default
title: MATLAB
nav_order: 4
parent: Wrappers
---

The UDA MATLAB wrapper exposes `matpyuda.Client` over `pyuda`. It supports
single and batch data requests, typed signal arrays with dimensions and errors,
structured and video data, and access to the server's BYTES plugin.

Install the `.mltbx` add-on and matching Python adapter wheel for desktop
use. For managed installations, an environment module exposes the MATLAB
sources and the Python adapter. MATLAB must use the Python environment that
contains the adapter, `pyuda`, and NumPy.

```matlab
pyenv
client = matpyuda.Client();
client.server = "uda.example.org";
client.port = 56565;
result = client.get("HELP::HELP()");
```

For installation, API details, and tests, see the
[MATLAB wrapper README on GitHub](https://github.com/ukaea/UDA/blob/develop/source/wrappers/matlab/README.md).
