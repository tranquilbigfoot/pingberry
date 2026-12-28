# What the tests need: Qt 4.8 and libolm, as on the phone. Used by tools/test-linux.sh.
FROM registry.fedoraproject.org/fedora:45
RUN dnf -y -q --setopt=install_weak_deps=False install gcc-c++ make qt-devel libolm-devel openssl-devel libexif-devel nodejs openssl && dnf clean all
RUN dnf -y -q --setopt=install_weak_deps=False install iproute opus-devel libvpx-devel && dnf clean all
