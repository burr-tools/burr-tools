# The Linux machine the released burrtools is built and packed on: an old
# enough Ubuntu that the program starts on the distributions people have (it
# needs a glibc at least as new as this one's), with Qt's official binaries
# and what BurrTools and scripts/package-qt.sh need.
#
#   docker build -t burrtools-linux -f scripts/linux-release.Dockerfile scripts
#   docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/src" -w /src burrtools-linux bash -ec '
#     meson setup build-linux --buildtype=release -Db_ndebug=true -Dqt_gui=enabled -Dpython=disabled
#     ninja -C build-linux burrtools
#     scripts/package-qt.sh build-linux artifacts/qt'
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive
# the libxcb-* and libxkbcommon-x11 libraries go into the AppImage
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates curl git xz-utils pkg-config python3 python3-pip file binutils imagemagick ccache \
      gcc-12 g++-12 cmake ninja-build \
      libgl-dev libopengl-dev libegl-dev libglu1-mesa-dev libvulkan-dev libfontconfig-dev libfreetype-dev libdbus-1-3 \
      libx11-dev libxext-dev libxfixes-dev libxi-dev libxrender-dev libxft-dev libxinerama-dev libxcursor-dev \
      libxkbcommon-dev libxkbcommon-x11-0 libpng-dev zlib1g-dev libcurl4-openssl-dev libglib2.0-0 \
      libxcb1-dev libxcb-cursor0 libxcb-glx0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
      libxcb-render-util0 libxcb-render0 libxcb-shape0 libxcb-shm0 libxcb-sync1 libxcb-util1 libxcb-xfixes0 \
      libxcb-xinerama0 libxcb-xkb1 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
      xvfb xauth libgl1-mesa-dri fonts-dejavu-core \
 && rm -rf /var/lib/apt/lists/* \
 && update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-12 100 \
 && update-alternatives --install /usr/bin/g++ g++ /usr/bin/g++-12 100 \
 && update-alternatives --install /usr/bin/cc cc /usr/bin/gcc-12 100 \
 && update-alternatives --install /usr/bin/c++ c++ /usr/bin/g++-12 100 \
 && pip3 install --no-cache-dir 'meson==1.9.1' 'aqtinstall>=3.3'

# the version macOS's app has too
RUN aqt install-qt linux desktop 6.11.3 linux_gcc_64 -m qtshadertools -O /opt/Qt
ENV PATH=/opt/Qt/6.11.3/gcc_64/bin:$PATH LD_LIBRARY_PATH=/opt/Qt/6.11.3/gcc_64/lib

# the mounted checkout belongs to someone else than the container's root; git,
# which gives the program its version, refuses it otherwise
RUN git config --system --add safe.directory '*'
