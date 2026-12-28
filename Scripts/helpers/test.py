"""
Test Execution Helper Module

Handles ctest and Valgrind invocation for Scripts/setup.py.
"""

import subprocess


def run_ctest(
    builder: str,
    build_enum: str,
    system: str,
    verbosity: str,
    shell_flag: bool,
) -> int:
    """
    Run tests using ctest.

    Args:
        builder: Build system (ninja, xcodebuild, cmake)
        build_enum: Build type (Release, Debug, RelWithDebInfo)
        system: Operating system (Linux, Darwin, Windows)
        verbosity: Verbosity flag
        shell_flag: Whether to use shell execution

    Returns:
        Exit code (0 for success, non-zero for failure)
    """
    try:
        ctest_cmd = ["ctest", "--output-on-failure", "--no-tests=error"]

        if system == "Windows" and builder != "ninja":
            ctest_cmd.extend(["-C", build_enum])
        if builder == "xcodebuild":
            ctest_cmd.extend(["-C", build_enum])
        if verbosity:
            ctest_cmd.append(verbosity)

        return subprocess.check_call(ctest_cmd, stderr=subprocess.STDOUT, shell=False)

    except subprocess.CalledProcessError:
        return 1
    except Exception:
        return 1


def run_valgrind_test(source_path: str, build_path: str, shell_flag: bool) -> int:
    """
    Run tests with Valgrind memory checking.

    Args:
        source_path: Path to source directory
        build_path: Path to build directory
        shell_flag: Whether to use shell execution

    Returns:
        Exit code (0 for success, non-zero for failure)
    """
    del source_path, shell_flag
    try:
        return subprocess.call(
            [
                "ctest",
                "--test-dir",
                build_path,
                "-T",
                "memcheck",
                "--output-on-failure",
                "--no-tests=error",
            ],
            shell=False,
        )
    except OSError:
        return 1
