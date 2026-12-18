---
layout: default
title: Wrappers
nav_order: 6
has_children: true
---

# Client wrappers

All the wrappers call the same C client library. Pick the one for your language:

| Wrapper | Status | How to get it | Page |
|:--------|:-------|:--------------|:-----|
| Python (PyUDA) | maintained; wheels on PyPI; tested for 2.10 | `pip install pyuda`, or built from the UDA install (`python_installer`) | [Python]({{ '/wrappers/python/' | relative_url }}) |
| C++ | maintained; built with UDA; tested for 2.10 | built unless `-DNO_CXX_WRAPPER=ON`; needs Boost headers | [C++]({{ '/wrappers/cxx/' | relative_url }}) |
| C | the core client API; tested for 2.10 | the UDA client library | [Using the UDA client]({{ '/client_usage/' | relative_url }}) |
| MATLAB | maintained; packaged as an add-on by CI; **not tested for 2.10** (no MATLAB licence available) | `.mltbx` add-on plus PyUDA | [MATLAB]({{ '/wrappers/matlab/' | relative_url }}) |
| IDL | legacy; built only if an IDL SDK is found; no CI; **not tested for 2.10** (no IDL licence available) | built with UDA (`NO_IDL_WRAPPER`), or standalone | [IDL]({{ '/wrappers/idl/' | relative_url }}) |
| Java | off by default; no CI; builds and gets data, but cannot free results or set options | `-DNO_JAVA_WRAPPER=OFF` | [Java, Fortran and others]({{ '/wrappers/other/' | relative_url }}) |
| Fortran, PHP, REST | unmaintained; Fortran does not compile, PHP is not built, REST imports a module that no longer exists | not built | [Java, Fortran and others]({{ '/wrappers/other/' | relative_url }}) |

Server address, port, timeouts and options work the same way in every wrapper: see
[Using the UDA client]({{ '/client_usage/' | relative_url }}). Install the client first:
[Client installation]({{ '/client_installation/' | relative_url }}).

A request is a signal name and a source, for example `("help::version()", "")`: see
[Request syntax]({{ '/client_usage/requests/' | relative_url }}).
