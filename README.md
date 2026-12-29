# TerminalX

TerminalX is a command prompt for **Windows, Linux, and macOS**. Both the [Python edition](#python-edition) and [standalone C edition](#c-edition) provide the same **43 built-in commands and 19 aliases**.

Use Windows-style commands and Unix aliases in the same session. For example, `dir` and `ls` list the same files, and `type` and `cat` read the same text. Both lines below search for the same phrase and print each matching line with its filename and line number.

```text
findstr "def test_" tests/test_terminalx.py
grep "def test_" tests/test_terminalx.py
```

## Quick start

Clone the repository once, then choose either edition. Run the setup commands in your system terminal.

```sh
git clone https://github.com/amalbijoy/TerminalX.git
cd TerminalX
```

### Python edition

Use Python 3.8 or newer. From an active virtual environment, install the package and its `psutil` dependency, then launch TerminalX.

```sh
python -m pip install -e .
terminalx
```

You can also run [TerminalX.py](TerminalX.py) directly with `python TerminalX.py`. Without `psutil`, some process, memory, and network details are unavailable.

### C edition

Build [TerminalX.c](TerminalX.c) from the repository root with a C11 compiler. Keep the [native/](native/) directory alongside the source when compiling. The resulting executable runs without Python or `psutil`.

**Linux and macOS**

```sh
cc -std=c11 -Wall -Wextra TerminalX.c -o terminalx-c
./terminalx-c
```

**Windows with MinGW-w64 and PowerShell**

```powershell
gcc -std=c11 -Wall -Wextra TerminalX.c -o terminalx-c.exe -lws2_32 -liphlpapi -lpsapi
.\terminalx-c.exe
```

## Try it

From the repository root, enter these commands at either TerminalX prompt. This example reads the test files without changing them.

```text
cd tests
ls
help grep
grep "def test_" test_terminalx.py
cd ..
exit
```

Run `help` to see all commands. Use `help` with a command or alias, such as `help grep`, to see its syntax and other names.

## Command reference

Aliases appear in parentheses. Command names are case-insensitive.

| Task | Commands |
| --- | --- |
| Navigate and list files | `dir` (`ls`), `cd` (`pwd`), `tree`, `attrib` |
| Create and organize | `md` (`mkdir`), `touch`, `copy` (`cp`), `move` (`mv`), `ren` (`rename`) |
| Remove files or empty directories | `del` (`delete`, `rm`), `rd` (`rmdir`) |
| Read text | `type` (`cat`), `more`, `head`, `tail` |
| Search, sort, and compare | `findstr` (`grep`, `find`), `sort`, `fc` |
| Inspect the system | `ver` (`version`), `systeminfo`, `hostname`, `whoami`, `date`, `time`, `diskpart` |
| Inspect or stop processes | `tasklist` (`ps`), `taskkill` (`kill`) |
| Check networking | `ipconfig`, `ping`, `netstat`, `nslookup` |
| Manage the environment | `set`, `path`, `where` (`which`), `echo`, `timeout` |
| Control the prompt | `title`, `color`, `clear` (`cls`), `help`, `quit` (`exit`, `logout`) |
| Report unsupported operations | `compact`, `cipher` |

## Behavior and limits

- **Paths and searches.** Use double quotes around paths or phrases containing spaces. Built-ins preserve Windows backslashes. `grep` searches for literal text and ignores case.
- **Directory links.** Both editions refuse to move a directory link with a trailing separator. To move the link itself, omit the trailing slash. `tree` lists a link supplied as its root without traversing it.
- **Directory moves in Python.** Use a named directory as the source. Moving a directory onto itself is rejected. Directory moves fall back to copying and removing the source only when crossing filesystems.
- **Moving files.** When a move needs to copy across filesystems, both editions refuse a symbolic link as the destination file. The source, link and linked file stay intact. Python only falls back to copying on a cross-filesystem error. When replacing an existing file across filesystems, it uses a temporary hard link to restore the destination if removing the source fails. If the volume cannot create that link, the move stops before replacement.
- **Paging.** `more` pauses every 20 lines on interactive input. Piped scripts print the entire file without consuming the next command.
- **Files and disks.** `rd` removes only empty directories. Unquoted `*` and `?` in `del` or `rm` can permanently delete multiple files. `diskpart` is read-only. `compact` and `cipher` report that the requested operation is unsupported.
- **External programs.** If a command is not built in, TerminalX starts the program directly with your permissions. Programs inherit session changes made with `set` and `path`. TerminalX does not interpret pipelines, redirection, or shell scripts.
- **Platform differences.** System information, process names, network interfaces, colors, and error messages depend on the host. `ping` and `netstat` require the corresponding system utilities. Python keeps an in-memory command history and supports full Unicode case folding. Use Python for cross-filesystem directory moves or wildcards in Windows directory names.

## Testing

Run these checks from the repository root with Python and a C11 compiler installed.

```sh
python tools/sync_commands.py --check
python -m unittest discover -s tests -v
```

[GitHub Actions](https://github.com/amalbijoy/TerminalX/actions/workflows/ci.yml) tests both editions on Linux, Windows, and macOS. [The comparison suite](tests/test_native.py) compiles the C program, runs the same commands in temporary directories, and checks output and file changes. Local runs skip the native suite if no compiler is available.

### Keeping the editions in sync

[TerminalX.py](TerminalX.py) defines the command names, aliases, help text, and version. After changing these, run `python tools/sync_commands.py` and commit the updated [native registry](native/registry.inc). For behavior changes, update both implementations and add a comparison test.

## License

[GNU General Public License v3.0 only](LICENSE)
