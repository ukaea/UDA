---
layout: default
title: MATLAB
nav_order: 4
parent: Wrappers
---

The UDA MATLAB wrapper exposes `matpyuda.Client` over `pyuda`. It supports
single and batch data requests, typed signal arrays with dimensions and errors,
structured and video data, and access to the server's BYTES plugin.

Install the `.mltbx` add-on and PyUDA from the same UDA release for desktop
use. For managed installations, the MATLAB module exposes the MATLAB
sources and loads the site's matching PyUDA module. Use `pyenv` to select
the Python environment that contains `pyuda.matlab`.

```matlab
pyenv
client = matpyuda.Client();
client.server = "uda.example.org";
client.port = 56565;
result = client.get("HELP::HELP()");
```

For installation, API details, and tests, see the
[MATLAB wrapper README on GitHub](https://github.com/ukaea/UDA/blob/develop/source/wrappers/matlab/README.md).
