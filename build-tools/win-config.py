# Copyright (c) 2026 Sine Nomine Associates
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions
# are met:
# 1. Redistributions of source code must retain the above copyright
#    notice, this list of conditions and the following disclaimer.
# 2. Redistributions in binary form must reproduce the above copyright
#    notice, this list of conditions and the following disclaimer in the
#    documentation and/or other materials provided with the distribution.
#
# THIS SOFTWARE IS PROVIDED BY THE AUTHOR `AS IS'' AND ANY EXPRESS OR
# IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
# OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
# IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
# INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
# NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
# THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

"""Configure the Windows build.

Find Visual Studio tools, the Windows SDK, and the Kerberos Compatibility SDK,
and write NTMakefile.config in src/config (much like configure writes
src/config/Makefile.config on Unix).

Run with --list to see what is installed and the options that select it.

Requires Python 3.7 or later and Visual Studio 2017 or later.
"""

from pathlib import Path
import argparse
import base64
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

# Only x64 builds are supported.
SYS_NAME = "amd64_w2k"
CPU = "AMD64"
ARCH = "x64"

#
# Template rendering
#


def render(variables, dst):
    """Write a file from its template, replacing each @NAME@ with its value.

    Exits with an error if the template has a placeholder with no value.

    Args:
        variables: Dict of placeholder names, without the @s, to values.
        dst: Path of the file to write; the template is dst with ".in" added.
    """
    src = dst.with_name(dst.name + ".in")
    with src.open("r") as f:
        content = f.read()

    for key in variables.keys():
        content = content.replace(f"@{key}@", variables[key])

    missing = sorted(set(re.findall(r"@([A-Z_]+)@", content)))
    if missing:
        sys.exit(f"win-config: {src}: no value for {', '.join(missing)}")

    with dst.open("w") as f:
        f.write(content)


def set_optional(variables, name, value):
    """Set an optional setting, commented out by @IF_<name>@ when unset.

    Args:
        variables: Dict of placeholder names to values, updated in place.
        name: Name of the setting, such as "CODESIGN_KERNEL".
        value: Value of the setting, or None to comment it out.
    """
    if value is None:
        variables[f"IF_{name}"] = "#"
        variables[name] = ""
    else:
        variables[f"IF_{name}"] = ""
        variables[name] = value


def path_list(paths):
    """Join paths with semicolons, as in INCLUDE and LIB.

    Args:
        paths: Iterable of paths.

    Returns:
        The paths as one string.
    """
    return ";".join(str(p) for p in paths)


#
# Helper functions
#


def version_key(version):
    """Make a sort key from a dotted version string.

    Args:
        version: Version such as "14.51.36231".

    Returns:
        Tuple of ints, such as (14, 51, 36231).
    """
    return tuple(int(n) for n in version.split("."))


def same_path(a, b):
    """Compare two paths, ignoring case and trailing separators.

    Args:
        a: First path.
        b: Second path.

    Returns:
        True if a and b name the same path.
    """
    return os.path.normcase(os.path.normpath(a)) == os.path.normcase(
        os.path.normpath(b)
    )


def run_tool(command, **kwargs):
    """Run a tool and return its output.

    Exits with an error, showing the tool's output, if the tool cannot
    be run or fails.

    Args:
        command: List of the program and its arguments.
        **kwargs: More arguments for subprocess.run(), such as text or env.

    Returns:
        The standard output, as bytes, or as str if text is true.
    """
    try:
        result = subprocess.run(command, capture_output=True, check=True, **kwargs)
    except OSError as e:
        sys.exit(f"win-config: {command[0]}: {e}")
    except subprocess.CalledProcessError as e:
        output = e.stdout + e.stderr
        if isinstance(output, bytes):
            output = output.decode(errors="replace")
        sys.exit(f"win-config: {command[0]} failed:\n{output}")
    return result.stdout


#
# Code signing
#


def cert_thumbprint(path):
    """Get the SHA-1 thumbprint of a certificate, as signtool /sha1 takes it.

    Exits with an error if the file is a .pfx, cannot be read, or is not
    a certificate.

    Args:
        path: Path of a .cer file, DER or PEM.

    Returns:
        The thumbprint, as upper case hex digits.
    """
    path = Path(path)
    if path.suffix.lower() in (".pfx", ".p12"):
        sys.exit(
            f"win-config: {path}: give the .cer file; the key must be in LocalMachine\\My"
        )
    try:
        data = path.read_bytes()
    except OSError as e:
        sys.exit(f"win-config: {e}")
    begin = b"-----BEGIN CERTIFICATE-----"
    if begin in data:
        body = data.split(begin, 1)[1].split(b"-----END CERTIFICATE-----", 1)[0]
        data = base64.b64decode(body)
    # A DER certificate is an ASN.1 SEQUENCE.
    if not data.startswith(b"\x30"):
        sys.exit(f"win-config: {path} is not a DER or PEM certificate")
    return hashlib.sha1(data).hexdigest().upper()


#
# Visual Studio detection
#


def visual_studio_instances():
    """Find the Visual Studio instances that have the C++ tools.

    Exits with an error if vswhere, from Visual Studio 2017 and later,
    is not installed.

    Returns:
        List of the instances, newest first, as dicts from vswhere -format json.
    """
    installer = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
    vswhere = installer / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.exists():
        sys.exit(
            f"win-config: {vswhere} not found; Visual Studio 2017 or later is required"
        )
    # fmt: off
    command = [
        str(vswhere), "-all", "-products", "*",
        "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
        "-format", "json", "-utf8",
    ]
    # fmt: on
    instances = json.loads(run_tool(command).decode("utf-8"))
    return sorted(
        instances, key=lambda i: version_key(i["installationVersion"]), reverse=True
    )


def find_visual_studio(path=None):
    """Find the Visual Studio installation to use.

    Exits with an error if there is none, or if path is not one.

    Args:
        path: Installation path from --with-vs, or None for the newest.

    Returns:
        The installation path.
    """
    instances = visual_studio_instances()
    if not instances:
        sys.exit("win-config: no Visual Studio with the C++ tools found")
    if path is None:
        return Path(instances[0]["installationPath"])
    for instance in instances:
        if same_path(instance["installationPath"], path):
            return Path(instance["installationPath"])
    sys.exit(
        f"win-config: {path} is not a Visual Studio with the C++ tools; see --list"
    )


def msvc_toolsets(vsdir):
    """Find the MSVC toolsets in a Visual Studio installation.

    Args:
        vsdir: Visual Studio installation path.

    Returns:
        Tuple of the toolset versions, newest first, and the default
        version, or None if there are none.
    """
    tools = vsdir / "VC" / "Tools" / "MSVC"
    if not tools.is_dir():
        return [], None
    versions = [d.name for d in tools.iterdir() if (d / "bin").is_dir()]
    versions.sort(key=version_key, reverse=True)
    default_file = (
        vsdir / "VC" / "Auxiliary" / "Build" / "Microsoft.VCToolsVersion.default.txt"
    )
    default = default_file.read_text().strip() if default_file.exists() else None
    if default not in versions:
        default = versions[0] if versions else None
    return versions, default


def check_toolset(vsdir, version):
    """Exit with an error unless a toolset version is installed.

    Args:
        vsdir: Visual Studio installation path.
        version: Toolset version, or a prefix such as "14.44", as
            vcvarsall -vcvars_ver takes it.
    """
    versions, _ = msvc_toolsets(vsdir)
    if not any(v == version or v.startswith(version + ".") for v in versions):
        sys.exit(
            f"win-config: MSVC toolset {version} is not installed in {vsdir}; see --list"
        )


def find_msbuild(vsdir):
    """Find the 64-bit MSBuild in a Visual Studio installation.

    Exits with an error if there is none.

    Args:
        vsdir: Visual Studio installation path.

    Returns:
        Path of MSBuild.exe.
    """
    # Visual Studio 2017 has MSBuild\15.0; 2019 and later, MSBuild\Current.
    for version in ("Current", "15.0"):
        msbuild = vsdir / "MSBuild" / version / "Bin" / "amd64" / "MSBuild.exe"
        if msbuild.exists():
            return msbuild
    sys.exit(f"win-config: no 64-bit MSBuild.exe found in {vsdir}")


def vcvars(vsdir, msvc_version=None, sdk_version=None):
    """Get the environment that vcvarsall.bat sets up.

    Exits with an error, showing the vcvarsall output, if it fails.

    Args:
        vsdir: Visual Studio installation path.
        msvc_version: Toolset version, or None for the default.
        sdk_version: Windows SDK version, or None for the newest.

    Returns:
        Dict of the environment variables, with upper case names.
    """
    vcvarsall = vsdir / "VC" / "Auxiliary" / "Build" / "vcvarsall.bat"
    args = [ARCH]
    if sdk_version is not None:
        args.append(sdk_version)
    if msvc_version is not None:
        args.append(f"-vcvars_ver={msvc_version}")
    args = " ".join(args)
    # cmd /u writes the output of set as UTF-16.
    command = f'cmd.exe /u /c "{vcvarsall}" {args} && set'
    result = subprocess.run(command, capture_output=True)
    output = result.stdout.decode("utf-16le", errors="replace")
    env = {}
    for line in output.splitlines():
        name, sep, value = line.partition("=")
        if sep:
            env[name.upper()] = value
    required = ["VCTOOLSINSTALLDIR", "WINDOWSSDKDIR", "WINDOWSSDKVERSION"]
    missing = [name for name in required if name not in env]
    if result.returncode != 0 or missing:
        sys.exit(f"win-config: {vcvarsall} {args} failed:\n{output}")
    return env


def msc_ver(msvcdir, env):
    """Get _MSC_VER from the compiler.

    Exits with an error if the compiler fails or gives no number.

    Args:
        msvcdir: Toolset directory, VCToolsInstallDir.
        env: Environment from vcvars().

    Returns:
        _MSC_VER as a string, such as "1951".
    """
    cl = msvcdir / "bin" / f"Host{ARCH}" / ARCH / "cl.exe"
    with tempfile.TemporaryDirectory() as tmpdir:
        source = Path(tmpdir) / "msc_ver.c"
        source.write_text("_MSC_VER\n")
        output = run_tool([str(cl), "/nologo", "/EP", str(source)], text=True, env=env)
    value = output.strip()
    if not value.isdigit():
        sys.exit(f"win-config: unexpected _MSC_VER from {cl}: {value}")
    return value


#
# Windows SDK detection
#


def windows_sdks():
    """Find the Windows SDKs under Windows Kits\\10.

    Returns:
        Tuple of the SDK root, or None if not found, and the installed
        versions, newest first.
    """
    # winreg exists only on Windows; import it here so this file can be
    # imported elsewhere, such as for tests.
    import winreg

    try:
        key = winreg.OpenKey(
            winreg.HKEY_LOCAL_MACHINE,
            r"SOFTWARE\Microsoft\Windows Kits\Installed Roots",
            0,
            winreg.KEY_READ | winreg.KEY_WOW64_32KEY,
        )
        with key:
            root = Path(winreg.QueryValueEx(key, "KitsRoot10")[0])
    except OSError:
        return None, []
    include = root / "Include"
    if not include.is_dir():
        return root, []
    versions = [d.name for d in include.iterdir() if (d / "um" / "windows.h").exists()]
    versions.sort(key=version_key, reverse=True)
    return root, versions


def check_sdk(version):
    """Exit with an error unless a Windows SDK version is installed.

    Args:
        version: SDK version, such as "10.0.26100.0".
    """
    _, versions = windows_sdks()
    if version not in versions:
        sys.exit(f"win-config: Windows SDK {version} is not installed; see --list")


#
# Kerberos Compatibility (Heimdal) SDK detection
#


def default_heimdal_sdk():
    """Get where the Kerberos Compatibility SDK installs itself.

    Returns:
        The SDK path under Program Files.
    """
    programfiles = os.environ.get(
        "ProgramW6432", os.environ.get("ProgramFiles", r"C:\Program Files")
    )
    return (
        Path(programfiles) / "Secure Endpoints" / "Kerberos Compatibility SDK" / "1.0"
    )


def is_heimdal_sdk(path):
    """Check for the Kerberos Compatibility SDK library the build links.

    Args:
        path: Directory to check.

    Returns:
        True if path has lib\\<CPU>\\heimdal.lib.
    """
    return (Path(path) / "lib" / CPU / "heimdal.lib").is_file()


def find_heimdal_sdk(path):
    """Find the Kerberos Compatibility SDK to use.

    Exits with an error if path is not the SDK, or if the SDK is not
    at its default location.

    Args:
        path: SDK path from --with-heimdal-sdk, or None for the default.

    Returns:
        The SDK path.
    """
    if path is not None:
        if not is_heimdal_sdk(path):
            sys.exit(
                f"win-config: {path} is not a Kerberos Compatibility SDK "
                f"(no lib\\{CPU}\\heimdal.lib); see --list"
            )
        return Path(path)
    sdk = default_heimdal_sdk()
    if not is_heimdal_sdk(sdk):
        sys.exit(
            f"win-config: Kerberos Compatibility SDK not found in {sdk}; "
            f"use --with-heimdal-sdk"
        )
    return sdk


#
# List
#


def list_installed():
    """Print the installed Visual Studio, toolsets, and SDKs for --list.

    Marks the defaults.
    """
    instances = visual_studio_instances()
    _, sdk_versions = windows_sdks()

    print("Visual Studio:")
    if not instances:
        print("  none found")
    for n, instance in enumerate(instances):
        vsdir = Path(instance["installationPath"])
        version = instance.get("catalog", {}).get(
            "productDisplayVersion", instance["installationVersion"]
        )
        print(f"  {vsdir}{' (default)' if n == 0 else ''}")
        print(f"    {instance.get('displayName', 'Visual Studio')} {version}")
        print("    MSVC toolsets:")
        versions, default = msvc_toolsets(vsdir)
        for v in versions:
            print(f"      {v}{' (default)' if v == default else ''}")

    print()
    print("Windows SDKs:")
    if not sdk_versions:
        print("  none found")
    for n, v in enumerate(sdk_versions):
        print(f"  {v}{' (default)' if n == 0 else ''}")

    print()
    print("Kerberos Compatibility SDK:")
    sdk = default_heimdal_sdk()
    if is_heimdal_sdk(sdk):
        print(f"  {sdk}")
    else:
        print("  not found; use --with-heimdal-sdk")


#
# NTMakefile.config file handling
#


def config_variables(args, afsroot):
    """Find the values for the placeholders in NTMakefile.config.in.

    Args:
        args: Command line options from argparse.
        afsroot: Top of the source tree.

    Returns:
        Dict of placeholder names, without the @s, to values.
    """
    vsdir = find_visual_studio(args.with_vs)
    if args.with_msvc_version is not None:
        check_toolset(vsdir, args.with_msvc_version)
    if args.with_sdk_version is not None:
        check_sdk(args.with_sdk_version)
    env = vcvars(vsdir, args.with_msvc_version, args.with_sdk_version)
    msvcdir = Path(env["VCTOOLSINSTALLDIR"])
    winkitsdir = Path(env["WINDOWSSDKDIR"])
    sdkver = env["WINDOWSSDKVERSION"].strip("\\")

    codesign_kernel = None
    if args.with_codesign_cert is not None:
        thumbprint = cert_thumbprint(args.with_codesign_cert)
        codesign_kernel = f"signtool sign /fd sha256 /sm /s My /sha1 {thumbprint}"

    variables = {
        "AFSROOT": str(afsroot),
        "SYS_NAME": SYS_NAME,
        "AFSDEV_BUILDTYPE": args.build_type.upper(),
        "AFSVER_CL": msc_ver(msvcdir, env),
        "CPU": CPU,
        "HEIMDALSDKDIR": str(find_heimdal_sdk(args.with_heimdal_sdk)),
        "WINSDKVER": sdkver,
        "MSBUILD_EXE": str(find_msbuild(vsdir)),
        "AFSDEV_BIN": path_list(
            [
                winkitsdir / "bin" / sdkver / ARCH,
                msvcdir / "bin" / f"Host{ARCH}" / ARCH,
            ]
        ),
        "AFSDEV_INCLUDE": path_list(
            [
                winkitsdir / "Include" / sdkver / "ucrt",
                winkitsdir / "Include" / sdkver / "shared",
                winkitsdir / "Include" / sdkver / "um",
                msvcdir / "include",
                msvcdir / "atlmfc" / "include",
            ]
        ),
        "AFSDEV_LIB": path_list(
            [
                winkitsdir / "Lib" / sdkver / "ucrt" / ARCH,
                winkitsdir / "Lib" / sdkver / "um" / ARCH,
                msvcdir / "lib" / ARCH,
                msvcdir / "atlmfc" / "lib" / ARCH,
            ]
        ),
    }
    set_optional(variables, "CODESIGN_USERLAND", None)
    set_optional(variables, "CODESIGN_KERNEL", codesign_kernel)
    return variables


def main():
    """Parse the command line, and write NTMakefile.config or list for --list."""
    parser = argparse.ArgumentParser(
        usage="python build-tools\\win-config.py [options]",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        description="""\
Write src\\config\\NTMakefile.config for the Windows build.  Visual Studio,
the Windows SDK, and the Kerberos Compatibility SDK are detected; the
options below change the defaults.

To build, from the top of the source tree:

  python build-tools\\win-config.py
  set PATH=<vs>\\VC\\Tools\\MSVC\\<version>\\bin\\Hostx64\\x64;%PATH%
  nmake /a /f NTMakefile install

<vs> is the Visual Studio installation and <version> is the MSVC toolset
version, as shown by --list.  Instead of setting PATH, nmake.exe may be
run by its full path.""",
    )
    parser.add_argument(
        "--list",
        action="store_true",
        help="list the installed Visual Studio, toolsets, and SDKs, and exit",
    )
    selection = parser.add_argument_group("tool chain selection")
    selection.add_argument(
        "--with-vs",
        metavar="PATH",
        help="Visual Studio installation (default: the newest)",
    )
    selection.add_argument(
        "--with-msvc-version",
        metavar="VERSION",
        help="MSVC toolset version (default: the installation's default)",
    )
    selection.add_argument(
        "--with-sdk-version",
        metavar="VERSION",
        help="Windows SDK version (default: the newest)",
    )
    selection.add_argument(
        "--with-heimdal-sdk",
        metavar="PATH",
        help="Kerberos Compatibility SDK (default: its standard install location)",
    )
    build = parser.add_argument_group("build")
    build.add_argument(
        "--with-codesign-cert",
        metavar="FILE",
        help="sign the redirector drivers with this certificate (.cer), "
        "whose key is in LocalMachine\\My (default: do not sign)",
    )
    build.add_argument(
        "--build-type",
        choices=("free", "checked"),
        default="free",
        type=str.lower,
        help="build type: free or checked (default: free)",
    )
    args = parser.parse_args()

    if args.list:
        list_installed()
        return

    afsroot = Path(__file__).resolve().parent.parent
    variables = config_variables(args, afsroot)
    makefile_config = afsroot / "src" / "config" / "NTMakefile.config"
    render(variables, makefile_config)
    print(f"win-config: wrote {makefile_config}")


if __name__ == "__main__":
    main()
