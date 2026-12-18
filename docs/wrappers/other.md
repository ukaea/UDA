---
layout: default
title: Java, Fortran and others
nav_order: 5
parent: Wrappers
---

# Java, Fortran, PHP and REST
{:.no_toc}

Python, C++, MATLAB and IDL are the wrappers to use. The others in `source/wrappers` are older, and are in
very different states, summarised here.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Java: builds, partly works

A JNI wrapper (`jIdam.Idam`, in `source/wrappers/java`). It is **off by default** (`NO_JAVA_WRAPPER` is `ON`) and no CI
job builds it. Configure with `-DNO_JAVA_WRAPPER=OFF`; it needs the full JDK, with the JNI headers (and, for CMake's FindJNI, the AWT component). On Debian/Ubuntu install `default-jdk`: with `default-jdk-headless` CMake reports `missing: AWT` and the wrapper is silently skipped.
It builds `UDA.jar` and `libuda_jni`. `UDA.jar` is installed to `<prefix>/java` (`share/uda/java` with the GNU layout) and `libuda_jni` to `<prefix>/lib`, so run Java with `-Djava.library.path=<prefix>/lib` and the library path of the UDA client set.
With JDK 25 it compiles (with warnings that source/target 8 is obsolete) and a request runs:

```java
import jIdam.Idam;

public class Demo {
    public static void main(String[] args) {
        Idam.putIdamServer(args[0], Integer.parseInt(args[1]));

        int handle = Idam.idamGetAPI("testplugin::array1dtest()", "");
        if (handle < 0 || Idam.getIdamErrorCode(handle) != 0) {
            System.err.println("UDA error " + Idam.getIdamErrorCode(handle) + ": " + Idam.getIdamErrorMsg(handle));
            System.exit(1);
        }
        System.out.println("rank " + Idam.getIdamRank(handle) + ", points " + Idam.getIdamDataNum(handle));
        double[] data = Idam.getIdamDoubleData(handle);
        double[] axis = Idam.getIdamDoubleDimData(handle, 0);
        System.out.println("data[0..2] = " + data[0] + " " + data[1] + " " + data[2]);
        System.out.println("dim 0: " + axis.length + " points, last " + axis[axis.length - 1]);
    }
}
```

```sh
javac -cp <prefix>/java/UDA.jar Demo.java
java -Djava.library.path=<prefix>/lib -cp <prefix>/java/UDA.jar:. Demo uda.example.org 56565
```

```
rank 1, points 100
data[0..2] = 0.0 1.0 2.0
dim 0: 100 points, last 99.0
```

The class is a flat set of static methods mirroring the C accessors of [The C API]({{ '/client_usage/c-api/' | relative_url }}):
typed array getters (`getIdamDoubleData`, `getIdamIntData`, ...), `getIdamDimLabel`, `getIdamErrorCode`, and so on.
There is a known problem: `Idam.java` declares `udaFree`, `udaFreeAll`, `udaSetProperty`, `udaGetProperty`,
`udaResetProperty`, `udaResetProperties`, `udaSetClientFlag`, `udaResetClientFlag` and `udaGetLastHandle`, but the
library exports the older names (`idamFree`, `idamFreeAll`, `setIdamProperty`, ...) that the Java class does not declare. Calling `udaFree` or `udaSetProperty` throws `UnsatisfiedLinkError`, and so do the other declared methods that the library does not export. The mismatch is not new in 2.10: it dates from the rename of `idamFree` to `udaFree` in 2.7.2. From Java in this release, results cannot be freed and options cannot be set.
Cancelling requests is not wired up for Java.

## Fortran: does not build

`source/wrappers/fortran` (`accAPI_F.c`, `accAPI_F.h`) holds Fortran-callable wrappers (`idamgetapi_`, `getidamrank_`,
`getidamdatablock_`, ...). No CMake file builds them, and `accAPI_F.c` includes `idamClient.h` and `idamGetAPI.h`,
which no longer exist, so compiling it against the 2.10 client fails
(`fatal error: 'idamClient.h' file not found`). Treat it as unmaintained source.

## PHP and REST: stale

- `source/wrappers/PHP` is a PHP extension (`php_idamgetapi.cpp`) whose `add_subdirectory( PHP )` is commented out in
  `source/wrappers/CMakeLists.txt`.
- `source/wrappers/REST` is a small Flask application (`udarest`) that `source/wrappers/CMakeLists.txt` does not reference, so it is neither built nor installed. It imports a module
  called `pyidam`, the old name of PyUDA, so it does not run with the current [Python wrapper]({{ '/wrappers/python/' | relative_url }}).
  Its idea, a web page that calls `client.get(signal, source)` and returns `result.jsonify()`, is easy to
  rebuild on PyUDA.
