---
layout: default
title: Docker
parent: Client installation
nav_order: 5
---

# UDA in a container
{:.no_toc}

No prebuilt UDA images are published. The repository's Dockerfiles build the same `.deb` and `.rpm` packages
that the release workflow publishes (client, server and tools together), which you can then install into any
image you like.

## Build the packages

```sh
git clone https://github.com/ukaea/UDA.git
cd UDA

docker build \
    --build-arg INSTALL_DIR=/usr \
    --build-arg CLIENT_ONLY=OFF \
    -f docker/Dockerfile.ubuntu24.04 \
    -t uda-ubuntu24.04 .

id=$(docker create uda-ubuntu24.04)
docker cp $id:/uda/build ./uda-build
docker rm $id
ls uda-build/*.deb
```

Use `docker/Dockerfile.rocky8` for an `.rpm` for Rocky Linux 8. The build compiles UDA, runs the installed-package
smoke tests and packages it; it takes a while. This is what the
[binary distributions workflow](https://github.com/ukaea/UDA/blob/main/.github/workflows/build_binaries.yml) runs.

## Install the package in your image

```dockerfile
FROM ubuntu:24.04
COPY uda-build/uda_*.deb /tmp/
RUN apt-get update && apt-get install -y /tmp/uda_*.deb
```

Then `uda_cli --help` runs inside the container. The package does not start a server; see
[Run the server]({{ '/server_installation/running' | relative_url }}).

## Python only

For a Python client in an image you do not need any of this: run `pip install pyuda`
(see [Python (pip)]({{ '/client_installation/python' | relative_url }})).
