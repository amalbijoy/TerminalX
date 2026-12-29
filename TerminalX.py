"""TerminalX, a cross-platform terminal with CMD-style built-ins."""

import errno
import getpass
import glob
import os
import platform
import re
import shlex
import shutil
import socket
import stat
import subprocess
import sys
import tempfile
import time
from collections import deque
from datetime import datetime
from functools import wraps
from itertools import islice, zip_longest
from pathlib import Path

try:
    import psutil
    from psutil import Error as ProcessError
except ImportError:  
    psutil = None
    ProcessError = OSError

__version__ = "1.1.0"

COLOR_CODES = {
    "default": "\033[0m",
    "red": "\033[91m",
    "green": "\033[92m",
    "yellow": "\033[93m",
    "blue": "\033[94m",
    "cyan": "\033[96m",
    "bright_red": "\033[1;31m",
    "bright_green": "\033[1;32m",
}
if not sys.stdout.isatty() or "NO_COLOR" in os.environ:
    COLOR_CODES = dict.fromkeys(COLOR_CODES, "")

CURRENT_COLOR = COLOR_CODES["default"]
CURRENT_DIR = os.getcwd()
COMMAND_HISTORY = []
ENVIRONMENT_VARS = os.environ
COMMANDS = {}
ALIASES = {}

def _command(name, usage="", aliases=()):
    """Register a built-in and keep its aliases, usage and help together."""
    def register(handler):
        @wraps(handler)
        def invoke(args=""):
            try:
                if not usage and args.strip():
                    raise ValueError(f"Usage: {name.upper()}")
                return handler(args.strip())
            except (OSError, ValueError, OverflowError, ProcessError) as exc:
                print(f"{name.upper()}: {exc}")
        invoke.usage = f"{name.upper()} {usage}".rstrip()
        COMMANDS[name] = invoke
        for alias in aliases:
            ALIASES[alias] = name
        return invoke

    return register

def _arguments(text):
    """Group double-quoted fields without treating Windows backslashes as escapes."""
    lexer = shlex.shlex(text, posix=True)
    lexer.whitespace_split = True
    lexer.escape = lexer.commenters = ""
    lexer.quotes = '"'
    return list(lexer)

def _path(text):
    # One-path commands historically also allow unquoted spaces.
    if '"' in text:
        fields = _arguments(text)
        if len(fields) != 1:
            raise ValueError("Expected one path. Put paths with spaces in double quotes.")
        text = fields[0]
    if not text:
        raise ValueError("A path is required.")
    return text

def _is_decimal(text):
    """Accept ASCII decimal digits only, matching the native C edition."""
    return bool(text) and text.isascii() and text.isdigit()

def _is_link(path):
    """Match symlinks on POSIX and reparse points (symlinks/junctions) on Windows."""
    if os.name == "nt":
        try:
            return bool(os.lstat(path).st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)
        except OSError:
            return False
    return os.path.islink(path)

def _current_user():
    """Return the current username without failing on unmapped UIDs in Python < 3.13."""
    try:
        return getpass.getuser()
    except (OSError, KeyError):
        return "Unknown"

def _strip_trailing_separators(path):
    drive, tail = os.path.splitdrive(path)
    seps = os.sep + (os.altsep or "")
    stripped = tail.rstrip(seps)
    return drive + (stripped or tail[:1])

def _entry_path(path):
    # A trailing separator or /. names the same directory entry. Preserve
    # intermediate components so that symlinks followed by .. keep their meaning.
    path = _strip_trailing_separators(path)
    while os.path.basename(path) == os.curdir and os.path.dirname(path):
        path = _strip_trailing_separators(os.path.dirname(path))
    return path

def _pair(text):
    fields = _arguments(text)
    if len(fields) != 2 or not all(fields):
        raise ValueError("Expected two arguments. Put paths with spaces in double quotes.")
    return fields

def show_banner():
    banner = f"""{COLOR_CODES['bright_red']}
████████╗███████╗██████╗░███╗░░░███╗██╗███╗░░██╗░█████╗░██╗░░░░░██╗░░██╗
╚══██╔══╝██╔════╝██╔══██╗████╗░████║██║████╗░██║██╔══██╗██║░░░░░╚██╗██╔╝
░░░██║░░░█████╗░░██████╔╝██╔████╔██║██║██╔██╗██║███████║██║░░░░░░╚███╔╝░
░░░██║░░░██╔══╝░░██╔══██╗██║╚██╔╝██║██║██║╚████║██╔══██║██║░░░░░░██╔██╗░
░░░██║░░░███████╗██║░░██║██║░╚═╝░██║██║██║░╚███║██║░░██║███████╗██╔╝╚██╗
░░░╚═╝░░░╚══════╝╚═╝░░╚═╝╚═╝░░░░░╚═╝╚═╝╚═╝░░╚══╝╚═╝░░╚═╝╚══════╝╚═╝░░╚═╝
{COLOR_CODES['default']}"""
    try:
        print(banner)
    except UnicodeEncodeError:
        pass  # The version line also works on legacy Windows code pages.
    print(f"{COLOR_CODES['bright_green']}TerminalX [Version {__version__}]{COLOR_CODES['default']}")
    print("Type HELP for commands.")

# File and directory commands

@_command("dir", "[path]", ("ls",))
def cmd_dir(args):
    """List files and subdirectories."""
    path = _path(args) if args else CURRENT_DIR
    items = sorted(os.listdir(path))
    print(f" Directory of {path}\n")
    files = directories = total = 0
    for item in items:
        try:
            info = os.stat(os.path.join(path, item))
            stamp = datetime.fromtimestamp(info.st_mtime).strftime("%m/%d/%Y  %I:%M %p")
            if stat.S_ISDIR(info.st_mode):
                directories += 1
                print(f"{stamp}    <DIR>          {item}")
            else:
                files += 1
                total += info.st_size
                print(f"{stamp}        {info.st_size:>12,} {item}")
        except (OSError, OverflowError, ValueError) as exc:
            print(f"{item}: {exc}")
    print(f"{files:>15} File(s) {total:>15,} bytes")
    print(f"{directories:>15} Dir(s)")

@_command("cd", "[/D] [path]", ("pwd",))
def cmd_cd(args):
    """Show or change the working directory."""
    global CURRENT_DIR
    if not args:
        print(CURRENT_DIR)
        return
    if args.lower().startswith(("/d ", "/d\t")):
        args = args[2:].lstrip()
    path = os.path.expanduser(_path(args))
    if os.name == "nt" and re.fullmatch("[a-zA-Z]:", path):
        path += "\\"
    os.chdir(path)
    CURRENT_DIR = os.getcwd()

@_command("md", "path", ("mkdir",))
def cmd_md(args):
    """Create a directory and any missing parents."""
    os.makedirs(_path(args), exist_ok=True)
    print("Directory created successfully.")

@_command("rd", "path", ("rmdir",))
def cmd_rd(args):
    """Remove one empty directory. Recursive deletion is unsupported."""
    if any(part.lower() in ("/s", "/q") for part in _arguments(args)):
        raise ValueError("Only empty directories can be removed. /S and /Q are unsupported.")
    os.rmdir(_path(args))
    print("Directory removed successfully.")

def _transfer_pair(args):
    source, destination = _pair(args)
    clean = _strip_trailing_separators(source)
    if source != clean and not os.path.isdir(clean):
        raise ValueError("Source is not a directory.")
    return source, destination

def _copy_file(source, destination, *, follow_destination=True):
    """Publish a complete copy, including when a move crosses filesystems."""
    if not os.path.isfile(source):
        raise ValueError("Expected a regular source file.")
    if os.path.isdir(destination):
        destination = os.path.join(destination, os.path.basename(source))
    if _is_link(destination):
        if not follow_destination:
            raise FileExistsError(f"Cannot move through a destination link: {destination}")
        try:
            destination = str(Path(destination).resolve(strict=True))
        except RuntimeError as exc:
            raise ValueError("Cannot resolve destination link.") from exc
    if os.path.exists(destination):
        if not os.path.isfile(destination) or os.path.samefile(source, destination):
            raise ValueError("Destination must be a different regular file.")
        if not os.access(destination, os.W_OK):
            raise PermissionError(f"Cannot write to {destination}")

    # Keep the staging file on the target volume and close it before replacing
    # the destination on Windows. Never truncate the old file in place.
    staged = None
    try:
        with open(source, "rb") as reader, tempfile.NamedTemporaryFile(
            dir=os.path.dirname(destination) or ".", prefix=".terminalx-", delete=False
        ) as writer:
            staged = writer.name
            shutil.copyfileobj(reader, writer)
            writer.flush()
            os.fsync(writer.fileno())
        shutil.copystat(source, staged)
        os.replace(staged, destination)
        staged = None
    finally:
        if staged is not None:
            if os.name == "nt" and os.path.exists(staged):
                os.chmod(staged, stat.S_IWRITE)
            Path(staged).unlink(missing_ok=True)
    return destination

@_command("copy", "source destination", ("cp",))
def cmd_copy(args):
    """Copy a file to another file or directory."""
    source, destination = _transfer_pair(args)
    _copy_file(source, destination)
    print("1 file copied.")

def _copy_for_move(source, destination):
    # Rename replaces the link itself. A fallback copy must never write through it.
    return _copy_file(source, destination, follow_destination=False)

def _move_file_across_devices(source, target):
    # Hold on to the old file until deleting the source succeeds. If the
    # filesystem cannot preserve it, fail before touching the destination.
    backup_dir = backup = None
    if os.path.isfile(target) and not _is_link(target):
        backup_dir = tempfile.mkdtemp(dir=os.path.dirname(target) or ".", prefix=".terminalx-")
        backup = os.path.join(backup_dir, "original")
        try:
            os.link(target, backup)
        except OSError:
            os.rmdir(backup_dir)
            raise
    try:
        _copy_for_move(source, target)
        try:
            os.unlink(source)
        except OSError:
            if backup is None:
                os.unlink(target)
            else:
                # Leave the backup recoverable if restoring it also fails.
                saved, backup = backup, None
                os.replace(saved, target)
            raise
    finally:
        if backup is not None:
            os.unlink(backup)
        if backup_dir and not os.path.exists(os.path.join(backup_dir, "original")):
            os.rmdir(backup_dir)

@_command("move", "source destination", ("mv",))
def cmd_move(args):
    """Move a file or directory."""
    source, destination = _transfer_pair(args)
    directory = os.path.isdir(source)
    if directory:
        clean = _strip_trailing_separators(source)
        if os.path.basename(clean) in ("", os.curdir, os.pardir):
            raise ValueError("Specify a named directory to move.")
        if source != clean and _is_link(clean):
            raise ValueError("Remove the trailing separator to move the link itself.")
        source = clean
    target = destination
    # shutil.move tests exists() when moving into a directory, so it misses
    # an existing entry whose link target is gone.
    if os.path.isdir(destination):
        if directory and os.path.samefile(source, destination):
            raise ValueError("Cannot move a directory onto itself.")
        target = os.path.join(destination, os.path.basename(source))
        if os.path.lexists(target):
            raise FileExistsError(f"Destination already exists: {target}")
    elif _is_link(destination) and not os.path.exists(destination):
        raise FileExistsError(f"Destination already exists: {destination}")
    elif os.path.lexists(destination) and os.path.samestat(os.lstat(source), os.lstat(destination)):
        # A rename between hard links can succeed without removing either name.
        raise ValueError("Source and destination are the same file.")
    # shutil.move falls back to copying even on permission errors. An
    # ordinary failed rename must never publish a copy over the target.
    try:
        os.rename(source, target)
    except OSError as exc:
        if exc.errno != errno.EXDEV:
            raise
        if directory or _is_link(source):
            shutil.move(source, target, copy_function=_copy_for_move)
        else:
            _move_file_across_devices(source, target)
    print("Move completed.")

@_command("ren", "source newname", ("rename",))
def cmd_ren(args):
    """Rename a file or directory without replacing an existing item."""
    source, name = _pair(args)
    clean_source = _strip_trailing_separators(source)
    if not os.path.dirname(name):
        name = os.path.join(os.path.dirname(clean_source), name)
    if (clean_source != source and not _is_link(clean_source)
            and os.path.isdir(clean_source)):
        source = clean_source
    if os.path.lexists(name):
        raise FileExistsError(f"Destination already exists: {name}")
    os.rename(source, name)
    print("Rename completed.")

@_command("del", "filename or pattern", ("delete", "rm"))
def cmd_del(args):
    """Remove files only. Unquoted * and ? match multiple files."""
    if any(part.lower() in ("/s", "/p", "/q", "/f") for part in _arguments(args)):
        raise ValueError("Deletion switches are unsupported.")
    path = _path(args)
    if '"' not in args and ("*" in path or "?" in path):
        targets = glob.glob(path)
        if not targets:
            raise FileNotFoundError(f"No matches for {path}")
    else:
        targets = [path]
    # Check the full selection before modifying anything.
    for target in targets:
        if os.path.isdir(target) and not os.path.islink(target):
            raise IsADirectoryError(f"Cannot delete a directory: {target}")
    for target in targets:
        os.remove(target)
    print(f"{len(targets)} file(s) deleted.")


@_command("type", "file", ("cat",))
def cmd_type(args):
    """Display a UTF-8 text file."""
    with open(_path(args), encoding="utf-8") as stream:
        shutil.copyfileobj(stream, sys.stdout)

@_command("more", "file")
def cmd_more(args):
    """Display a text file one page at a time."""
    with open(_path(args), encoding="utf-8") as stream:
        for number, line in enumerate(stream):
            if number and number % 20 == 0 and sys.stdin.isatty():
                input("-- More --")
            print(line, end="")

@_command("head", "file")
def cmd_head(args):
    """Print the first ten lines."""
    with open(_path(args), encoding="utf-8") as stream:
        sys.stdout.writelines(islice(stream, 10))

@_command("tail", "file")
def cmd_tail(args):
    """Print the last ten lines."""
    with open(_path(args), encoding="utf-8") as stream:
        sys.stdout.writelines(deque(stream, maxlen=10))

@_command("touch", "file")
def cmd_touch(args):
    """Create an empty file or update its modification time."""
    path = _path(args)
    # Preserve the literal path. Normalizing "file/." would touch "file".
    if (path[-1] in (os.sep, os.altsep) or os.path.basename(path) == os.curdir) and not os.path.isdir(path):
        raise ValueError("This path requires an existing directory.")
    try:
        os.utime(path, None)
    except FileNotFoundError:
        with open(path, "ab"):
            pass

# System and process information

@_command("ver", aliases=("version",))
def cmd_ver(args):
    """Show TerminalX and operating system versions."""
    print(f"TerminalX [Version {__version__}]")
    print(f"Based on: {platform.system()} {platform.release()}")

@_command("systeminfo")
def cmd_systeminfo(args):
    """Show host, operating system, Python and memory information."""
    print(f"Host name: {socket.gethostname()}")
    print(f"Operating system: {platform.system()} {platform.release()}")
    print(f"OS version: {platform.version()}")
    print(f"Architecture: {platform.machine()}")
    print(f"Processor: {platform.processor() or 'Unknown'}")
    print(f"Python version: {platform.python_version()}")
    print(f"Current user: {_current_user()}")
    if psutil is None:
        print("Memory information requires psutil.")
    else:
        memory = psutil.virtual_memory()
        print(f"Total physical memory: {memory.total / 2**30:.1f} GiB")
        print(f"Available physical memory: {memory.available / 2**30:.1f} GiB")

@_command("hostname")
def cmd_hostname(args):
    """Display the computer name."""
    print(socket.gethostname())

@_command("whoami")
def cmd_whoami(args):
    """Display the current account."""
    domain = os.environ.get("USERDOMAIN")
    print((domain + "\\" if domain else "") + _current_user())

@_command("date")
def cmd_date(args):
    """Display the current date."""
    print(datetime.now().strftime("The current date is: %a %m/%d/%Y"))

@_command("time")
def cmd_time(args):
    """Display the current time."""
    now = datetime.now()
    print(f"The current time is: {now:%I:%M:%S}.{now.microsecond // 10000:02} {now:%p}")

@_command("tasklist", aliases=("ps",))
def cmd_tasklist(args):
    """Display running processes, process IDs and memory usage."""
    if psutil is None:
        fallback = ["tasklist"] if os.name == "nt" else ["ps", "aux"]
        subprocess.run(fallback, shell=False, check=False)
        return
    print(f"{'Image Name':<25} {'PID':<8} {'Memory Usage':>15}")
    for proc in psutil.process_iter(["pid", "name", "memory_info"]):
        info = proc.info
        memory = info.get("memory_info")
        usage = f"{memory.rss // 2**20} MiB" if memory else "Unknown"
        print(f"{info.get('name') or 'Unknown':<25} {info.get('pid', '?'):<8} {usage:>15}")

@_command("taskkill", "[/F] (/PID id | /IM name)", ("kill",))
def cmd_taskkill(args):
    """Terminate by PID or exact image name. /F requests forced termination."""
    parts = _arguments(args)
    if parts == ["/?"]:
        print(cmd_taskkill.usage)
        return
    if len(parts) == 1 and _is_decimal(parts[0]):
        parts.insert(0, "/pid")
    force = len(parts) == 3 and parts[0].lower() == "/f"
    if force:
        parts = parts[1:]
    elif len(parts) == 3 and parts[-1].lower() == "/f":
        force = True
        parts = parts[:-1]
    if len(parts) != 2 or not parts[1] or parts[0].lower() not in ("/pid", "/im"):
        raise ValueError(cmd_taskkill.usage)
    mode, value = parts
    if mode.lower() == "/pid" and (not _is_decimal(value) or int(value) <= 0):
        raise ValueError("Expected a positive process ID.")
    if psutil is None:
        print("Process management requires psutil.")
        return
    try:
        if mode.lower() == "/pid":
            targets = [psutil.Process(int(value))]
        else:
            targets = [
                p for p in psutil.process_iter(["name"])
                if (p.info["name"] or "").casefold() == value.casefold()
            ]
    except psutil.Error as exc:
        print(f"TASKKILL: {exc}")
        return
    if not targets:
        print(f"No process named {value} was found.")
    for process in targets:
        try:
            if force:
                process.kill()
            else:
                process.terminate()
            print(f"Sent a termination request to PID {process.pid}.")
        except psutil.Error as exc:
            print(f"TASKKILL: {exc}")

# Network utilities

@_command("ipconfig", "[/all]")
def cmd_ipconfig(args):
    """Show local IP addresses. /all also displays network masks."""
    if args.lower() not in ("", "/all"):
        raise ValueError(cmd_ipconfig.usage)
    host = socket.gethostname()
    print(f"Host name: {host}")
    if psutil is None:
        print("Addresses resolved for this host (install psutil for interface details):")
        for address in _resolve(host):
            print(address)
        return
    for name, entries in psutil.net_if_addrs().items():
        for entry in entries:
            if entry.family in (socket.AF_INET, socket.AF_INET6):
                mask = f"  mask {entry.netmask}" if args and entry.netmask else ""
                print(f"{name}: {entry.address}{mask}")

@_command("ping", "[-t | -n count | -c count] host")
def cmd_ping(args):
    """Ping one host. Use Ctrl+C to stop continuous mode."""
    parts = deque(_arguments(args))
    host = count = None
    continuous = False
    while parts:
        token = parts.popleft()
        if token.lower() == "-t" and count is None and not continuous:
            continuous = True
        elif token.lower() in ("-n", "-c") and count is None and not continuous:
            if not parts or not _is_decimal(parts[0]) or int(parts[0]) <= 0:
                raise ValueError(f"Expected a positive count after {token}.")
            count = int(parts.popleft())
        elif host is None and re.fullmatch(r"[a-zA-Z0-9:][a-zA-Z0-9.:-]*", token):
            host = token
        else:
            raise ValueError(cmd_ping.usage)
    if not host:
        raise ValueError(cmd_ping.usage)
    windows = platform.system() == "Windows"
    if continuous:
        options = ["-t"] if windows else []
    else:
        options = ["-n" if windows else "-c", str(count or 4)]
    subprocess.run(["ping", *options, host], shell=False, check=False)

@_command("netstat", "[options]")
def cmd_netstat(args):
    """Run the host system's netstat with optional arguments."""
    options = _arguments(args)
    if not options and platform.system() == "Linux":
        options = ["-tuln"]
    subprocess.run(["netstat", *options], shell=False, check=False)

def _resolve(host):
    results = socket.getaddrinfo(host, None, type=socket.SOCK_STREAM)
    return sorted({address[0] for *_, address in results})

@_command("nslookup", "[hostname]")
def cmd_nslookup(args):
    """Resolve a host using the system resolver."""
    host = args or input("Host name: ").strip()
    if host:
        for address in _resolve(host):
            print(f"{host}: {address}")

# Text processing

@_command("findstr", "[/I] text file", ("grep", "find"))
def cmd_findstr(args):
    """Search a UTF-8 file for literal text, ignoring case."""
    if args.lower().startswith(("/i ", "/i\t")):
        args = args[2:].lstrip()
    search, filename = _pair(args)
    needle = search.casefold()
    found = False
    with open(filename, encoding="utf-8") as stream:
        for number, line in enumerate(stream, 1):
            if needle in line.casefold():
                text = line.rstrip("\n")
                print(f"{filename}:{number}:{text}")
                found = True
    if not found:
        print("FINDSTR: No matches found.")

@_command("sort", "file")
def cmd_sort(args):
    """Print lines in sorted order."""
    with open(_path(args), encoding="utf-8") as stream:
        for line in sorted(line.rstrip("\n") for line in stream):
            print(line)

@_command("fc", "file1 file2")
def cmd_fc(args):
    """Compare two text files by line number."""
    left, right = _pair(args)
    different = False
    with open(left, encoding="utf-8") as first, open(right, encoding="utf-8") as second:
        for number, (a, b) in enumerate(zip_longest(first, second), 1):
            if a != b:
                different = True
                for filename, line in ((left, a), (right, b)):
                    print(f"***** {filename}")
                    text = line.rstrip("\n") if line is not None else "[end of file]"
                    print(f"{number:5}: {text}")
    if not different:
        print("FC: no differences encountered.")

# Filesystem and environment utilities

def _is_directory(entry):
    """Do not descend into directory links or Windows junctions."""
    if not entry.is_dir(follow_symlinks=False):
        return False
    if os.name == "nt":
        attributes = entry.stat(follow_symlinks=False).st_file_attributes
        return not (attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)
    return True

@_command("tree", "[path]")
def cmd_tree(args):
    """List the directory tree without following links."""
    root = _path(args) if args else CURRENT_DIR
    if _is_link(_entry_path(root)):
        print(root)
        return
    if not os.path.isdir(root):
        raise NotADirectoryError(root)
    # Keep a stack instead of consuming one Python call frame per directory.
    stack = [(root, "", "", True)]
    while stack:
        path, prefix, branch, descend = stack.pop()
        print(prefix + branch + (os.path.basename(path) if branch else path))
        if not descend:
            continue
        if branch:
            prefix += "    " if branch == "`-- " else "|   "
        try:
            with os.scandir(path) as entries:
                children = sorted(
                    (not _is_directory(entry), entry.name) for entry in entries
                )
        except OSError as exc:
            print(f"{prefix}[{exc}]")
            continue
        for index, (leaf, name) in enumerate(reversed(children)):
            branch = "|-- " if index else "`-- "
            stack.append((os.path.join(path, name), prefix, branch, not leaf))

@_command("attrib", "[path]")
def cmd_attrib(args):
    """List directory, read-only and hidden attributes."""
    paths = [_path(args)] if args else sorted(os.listdir(CURRENT_DIR))
    for path in paths:
        target = path if args else os.path.join(CURRENT_DIR, path)
        try:
            info = os.stat(target)
        except OSError as exc:
            print(f"ATTRIB: {exc}")
            continue
        attrs = "D" if stat.S_ISDIR(info.st_mode) else ""
        if not info.st_mode & stat.S_IWRITE:
            attrs += "R"
        if (getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_HIDDEN
                or os.path.basename(_entry_path(path)).startswith(".")):
            attrs += "H"
        print(f"{attrs:<10} {path}")

@_command("diskpart")
def cmd_diskpart(args):
    """Inspect current volume usage in a read-only prompt."""
    print("Read-only mode. LIST VOLUME shows the current filesystem. Use EXIT to return.")
    while True:
        try:
            choice = input("DISKPART> ").strip().lower()
        except (EOFError, KeyboardInterrupt):
            print()
            return
        if choice == "exit":
            return
        if choice in ("list disk", "list volume"):
            usage = shutil.disk_usage(CURRENT_DIR)
            print(f"{CURRENT_DIR}: {usage.total:,} bytes total, {usage.free:,} bytes free")
        else:
            print("Available commands: LIST VOLUME, LIST DISK, EXIT")

@_command("set", "[name[=value]]")
def cmd_set(args):
    """Show or set session variables. Use NAME= to remove one."""
    if not args:
        for key, value in sorted(ENVIRONMENT_VARS.items()):
            print(f"{key}={value}")
        return
    key, equals, value = args.partition("=")
    key = key.strip()
    if not key:
        raise ValueError("Missing variable name.")
    if equals:
        value = value.strip()
        if value:
            ENVIRONMENT_VARS[key] = value
        else:
            ENVIRONMENT_VARS.pop(key, None)
    elif key in ENVIRONMENT_VARS:
        print(f"{key}={ENVIRONMENT_VARS[key]}")
    else:
        print(f"Environment variable {key} not defined.")

@_command("path", "[search path]")
def cmd_path(args):
    """Show or update the search path inherited by new processes."""
    if args:
        ENVIRONMENT_VARS["PATH"] = args
    else:
        print(f"PATH={ENVIRONMENT_VARS.get('PATH', '')}")

@_command("echo", "[message | ON | OFF]")
def cmd_echo(args):
    """Print a message or set the echo state."""
    if not args:
        print(f"ECHO is {ENVIRONMENT_VARS.get('ECHO', 'ON')}.")
    elif args.upper() in ("ON", "OFF"):
        ENVIRONMENT_VARS["ECHO"] = args.upper()
    else:
        print(args)

@_command("compact", "[file]")
def cmd_compact(args):
    """Show compression support."""
    print("COMPACT is unsupported. No files were compressed.")

@_command("cipher", "[/W]")
def cmd_cipher(args):
    """Show encryption and free-space wipe support."""
    print("CIPHER is unsupported. No files were encrypted or data overwritten.")


@_command("where", "command", ("which",))
def cmd_where(args):
    """Find an executable using the session's search path."""
    name = _path(args)
    match = shutil.which(name, path=ENVIRONMENT_VARS.get("PATH", os.defpath))
    print(match or f"Could not find executable: {name}")

@_command("timeout", "[/T] seconds [/NOBREAK]")
def cmd_timeout(args):
    """Wait for a nonnegative number of seconds or until Ctrl+C."""
    fields = _arguments(args)
    if fields and fields[-1].lower() == "/nobreak":
        fields.pop()
    if fields and fields[0].lower() == "/t":
        fields.pop(0)
    if len(fields) != 1 or not _is_decimal(fields[0]):
        raise ValueError(cmd_timeout.usage)
    seconds = int(fields[0])
    print(f"Waiting for {seconds} seconds. Press Ctrl+C to stop.")
    time.sleep(seconds)

@_command("title", "text")
def cmd_title(args):
    """Set the title in compatible interactive terminals."""
    if not args or not args.isprintable():
        raise ValueError("Use a printable title.")
    if not sys.stdout.isatty():
        print("TITLE requires an interactive terminal.")
        return
    print(f"\033]0;{args}\007", end="", flush=True)

@_command("color", "[BG]")
def cmd_color(args):
    """Use two hex digits for background and text, e.g. COLOR 0A. Omit to reset."""
    global CURRENT_COLOR
    if not args:
        CURRENT_COLOR = COLOR_CODES["default"]
        return
    if not re.fullmatch("[0-9A-Fa-f]{2}", args) or args[0].lower() == args[1].lower():
        raise ValueError("Use two different hexadecimal digits, for example 0A.")
    if not COLOR_CODES["default"]:
        print("Prompt colors are disabled.")
        return
    # CMD uses BGR order for low bits, ANSI uses RGB.
    palette = (0, 4, 2, 6, 1, 5, 3, 7)
    background, foreground = (int(digit, 16) for digit in args)
    bg = (100 if background >= 8 else 40) + palette[background % 8]
    fg = (90 if foreground >= 8 else 30) + palette[foreground % 8]
    CURRENT_COLOR = f"\033[{bg};{fg}m"

@_command("help", "[command]")
def cmd_help(args):
    """List built-ins or show one command's syntax and aliases."""
    if args:
        key = args.lower()
        key = ALIASES.get(key, key)
        if key not in COMMANDS:
            print(f"No help available for: {args}")
            return
        handler = COMMANDS[key]
        print(handler.usage)
        print(handler.__doc__ or "")
        aliases = [alias for alias, name in ALIASES.items() if name == key]
        if aliases:
            print("Aliases: " + ", ".join(aliases))
        return
    print("TerminalX commands\n")
    for handler in COMMANDS.values():
        print(f"  {handler.usage:<33} {handler.__doc__ or ''}")
    print('\nUse HELP command for aliases. Put paths with spaces in double quotes.')

@_command("clear", aliases=("cls",))
def cmd_clear(args):
    """Clear the interactive screen."""
    # Only fixed commands are sent to the shell, never user input.
    if sys.stdout.isatty():
        os.system("cls" if os.name == "nt" else "clear")

@_command("quit", aliases=("exit", "logout"))
def cmd_quit(args):
    """Exit TerminalX."""
    print("Thank you for using TerminalX!")
    return True

def _run_external_command(command_line):
    """Let Windows parse its native command line. On POSIX pass an argv list."""
    if not command_line.strip():
        return
    try:
        command = command_line if os.name == "nt" else shlex.split(command_line)
        subprocess.run(command, shell=False, check=False)
    except ValueError as exc:
        print(f"Invalid command syntax: {exc}")
    except FileNotFoundError as exc:
        print(f"Command not found: {exc.filename or command_line.split()[0]}")
    except OSError as exc:
        print(f"Command failed: {exc}")

def execute_line(line):
    """Dispatch one line. Only QUIT and its aliases return True."""
    parts = line.split(maxsplit=1)
    if not parts:
        return False
    name = parts[0].lower()
    handler = COMMANDS.get(ALIASES.get(name, name))
    if handler is None:
        _run_external_command(line)
        return False
    return handler(parts[1] if len(parts) > 1 else "") is True

def _prompt_directory(path):
    """Shorten the home directory only when it is a complete path component."""
    if os.path.splitdrive(path)[0]:
        return path
    home = os.path.expanduser("~")
    if path == home:
        return "~"
    if path.startswith(home + os.sep):
        return "~" + path[len(home):]
    return path

def main():
    """Run the TerminalX prompt."""
    global CURRENT_DIR
    cmd_clear()
    show_banner()
    while True:
        try:
            # A directory removed by another program must not trap the prompt.
            try:
                CURRENT_DIR = os.getcwd()
            except FileNotFoundError:
                CURRENT_DIR = os.path.expanduser("~")
                os.chdir(CURRENT_DIR)
            display_dir = _prompt_directory(CURRENT_DIR) if sys.stdin.isatty() else CURRENT_DIR
            prompt = f"{CURRENT_COLOR}{display_dir}>{COLOR_CODES['default']}"
            line = input(prompt).strip()
            if not line:
                continue
            COMMAND_HISTORY.append(line)
            if execute_line(line):
                break
        except KeyboardInterrupt:
            print("^C")
        except EOFError:
            print("\nThank you for using TerminalX!")
            break
        except OSError as exc:
            print(f"TerminalX: {exc}")
            break

if __name__ == "__main__":
    main()
