# Fedora package of XyGrib, built against Fedora's own Qt 6 and OpenSSL.
# CI (.github/workflows/fedora.yml) builds it from `git archive` with
#   rpmbuild -ba --define "xyversion <version>" --define "xyrelease <n>"
%global xyversion_default 1.3.1

Name:           xygrib
Version:        %{?xyversion}%{!?xyversion:%{xyversion_default}}
Release:        %{?xyrelease}%{!?xyrelease:1}%{?dist}
Summary:        Weather forecast (GRIB) viewer and downloader
License:        GPL-3.0-or-later
URL:            https://github.com/frfa/XyGrib
Source0:        xygrib-%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  ninja-build
BuildRequires:  gcc-c++
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qt5compat-devel
BuildRequires:  proj-devel
BuildRequires:  libnova-devel
BuildRequires:  openjpeg2-devel
BuildRequires:  libpng-devel
BuildRequires:  zlib-devel
BuildRequires:  bzip2-devel
BuildRequires:  libaec-devel
BuildRequires:  desktop-file-utils

# Native Wayland windows, and the translations of Qt's standard dialogs
Requires:       qt6-qtwayland
Requires:       qt6-qttranslations
Requires:       hicolor-icon-theme

%description
XyGrib displays GRIB weather forecast files (wind, pressure, rain,
temperature, clouds, waves, ...) on a map, as meteotables and Skew-T
diagrams, and downloads forecasts directly from GFS, ICON, ECMWF and
other models.

%prep
%autosetup -n xygrib-%{version}

%build
# Release, as on the other platforms: Fedora's cmake macro passes the
# release flags, which CMake otherwise reports as unused (and a Fortran
# one, which a C/C++ project never uses: --no-warn-unused-cli). No percent
# signs in comments here: RPM expands macros even inside them.
%cmake -G Ninja -DCMAKE_BUILD_TYPE=Release --no-warn-unused-cli -DGNU_PACKAGE=ON -DGEN_TRANSLATIONS=OFF
%cmake_build

%install
%cmake_install
# the old wind-barb pixmap from the CMake install rule: the sun icon below
# replaces it
rm -f %{buildroot}%{_datadir}/pixmaps/xygrib.png
# drop the translation sources; the compiled .qm files are what is loaded
find %{buildroot}%{_datadir}/openGribs -name '*.ts' -delete
# desktop entry and the sun icon (as on Windows and macOS); the app id of
# a non-AppImage build is "xygrib" (QGuiApplication::desktopFileName)
mkdir -p %{buildroot}%{_datadir}/applications
cat > %{buildroot}%{_datadir}/applications/xygrib.desktop <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=XyGrib
GenericName=GRIB file viewer
Comment=Weather forecast (GRIB) viewer
Exec=XyGrib %f
Icon=xygrib
Terminal=false
StartupNotify=true
StartupWMClass=xygrib
Categories=Science;Geoscience;Education;
DESKTOP
desktop-file-validate %{buildroot}%{_datadir}/applications/xygrib.desktop
install -Dm644 data/img/xyGrib_sun.png %{buildroot}%{_datadir}/icons/hicolor/32x32/apps/xygrib.png
for s in 48 64 128 256; do
    install -Dm644 data/img/xyGrib_$s.png %{buildroot}%{_datadir}/icons/hicolor/${s}x${s}/apps/xygrib.png
done

%files
%license LICENSE
%{_bindir}/XyGrib
%{_datadir}/openGribs/
%{_datadir}/applications/xygrib.desktop
%{_datadir}/icons/hicolor/*/apps/xygrib.png

%changelog
* Sun Dec 13 2026 XyGrib CI - %{version}-%{release}
- Built by CI from the repository
