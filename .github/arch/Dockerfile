# The system of the jobs in heavy-tests.yml: Arch Linux with GTK 4.24, for which the end-to-end suite is written.
#
# Arch moves every day, so all packages come from its archive, as they were on ARCH_DATE: the same file always gives the
# same versions, and a new version of a package cannot turn a pull request red. To update, set a newer date (and the base
# image of that week) in a pull request of its own: its checks run with the new packages already.
#
# arch-test-image.yml builds the image when this file changes. Its tag is the checksum of this file, see image-name.sh.
FROM docker.io/library/archlinux:base-devel-20261227.0.654923@sha256:b24d40a3edadc14246e3a45f250e92e4f3b64a2ba56d0ba9af91e22e3f5f9dd8
ARG ARCH_DATE=2027/01/01
RUN echo "Server=https://archive.archlinux.org/repos/$ARCH_DATE/\$repo/os/\$arch" > /etc/pacman.d/mirrorlist \
 && pacman -Syyuu --noconfirm --needed git cmake ninja ccache mold gdb gettext help2man \
    gtk4 libadwaita gtksourceview5 poppler-glib poppler poppler-data portaudio libsndfile lua54 libzip qpdf gtest librsvg \
    wayland-protocols libxkbcommon glycin glycin-gtk4 bubblewrap \
 && pacman -Scc --noconfirm
# What the tests run and look at. Several layers, as they are fetched and unpacked at the same time
RUN pacman -S --noconfirm --needed cage grim wl-clipboard ffmpeg dbus gst-plugins-base gst-plugins-good gst-libav \
    xorg-server-xvfb xorg-xauth xorg-xwayland mesa vulkan-icd-loader vulkan-swrast procps-ng diffutils unzip which \
    python python-numpy python-rich python-psutil python-gobject hunspell ghostscript shared-mime-info \
    desktop-file-utils xdg-utils \
 && pacman -Scc --noconfirm
RUN pacman -S --noconfirm --needed adwaita-cursors adwaita-fonts adwaita-icon-theme hicolor-icon-theme \
    gsettings-desktop-schemas noto-fonts noto-fonts-cjk noto-fonts-emoji noto-fonts-extra ttf-dejavu ttf-liberation \
    ttf-roboto \
 && pacman -Scc --noconfirm
RUN pacman -S --noconfirm --needed texlive-basic texlive-bin texlive-latex texlive-latexrecommended texlive-latexextra \
    texlive-fontsrecommended texlive-pictures texlive-plaingeneric \
 && pacman -Scc --noconfirm
# Two tests need a language with a decimal comma.
# The user of GitHub's machines has the ID 1001: what the container writes belongs to them
RUN printf '%s.UTF-8 UTF-8\n' en_US de_DE >> /etc/locale.gen && locale-gen && useradd -m -u 1001 runner
USER runner
