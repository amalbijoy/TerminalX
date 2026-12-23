# TerminalX

A cross-platform command prompt in Python and C. It combines Windows-style commands, Unix aliases and built-in system tools.

## What it is

[TerminalX.py](TerminalX.py) and the standalone [C edition](#c-edition) share 43 built-in commands and 19 aliases. Both run external programs directly when a command is not built in.

TerminalX implements a subset of CMD. Some commands depend on the host operating system, installed utilities, and available permissions.

## Features

### Built-in command groups

- File and directory operations: `DIR`, `CD`, `MD`, `RD`, `COPY`, `MOVE`, `DEL`, `REN`, `TYPE`, `MORE`
- System information: `VER`, `SYSTEMINFO`, `HOSTNAME`, `WHOAMI`, `DATE`, `TIME`
- Network tools: `PING`, `IPCONFIG`, `NETSTAT`, `NSLOOKUP`
- Process management: `TASKLIST`, `TASKKILL`
- Text and comparison tools: `FINDSTR`, `SORT`, `FC`, `TREE`, `ATTRIB`
- Environment and shell utilities: `SET`, `PATH`, `ECHO`, `WHERE`, `TIMEOUT`, `TITLE`, `COLOR`, `CLS`
- Text and file shortcuts: `HEAD`, `TAIL`, `TOUCH`
- Session controls: `HELP`, `EXIT`, `QUIT`

Run `help` to see the current command list or `help grep` to see a command’s syntax and aliases. `diskpart` only reports filesystem usage. `compact` and `cipher` report that compression, encryption and free-space wiping are unsupported.

### Unix-style aliases

Examples include:

```text
ls    → dir
cat   → type
cp    → copy
mv    → move
rm    → del
grep  → findstr
ps    → tasklist
kill  → taskkill
which → where
```

### Paths and text searches

Use double quotes around file paths or search phrases that contain spaces. Built-in commands preserve Windows backslashes. For example, `findstr "hello world" "app log.txt"` prints each matching line and its number. Searches ignore case.

### External command fallback

TerminalX starts external programs directly with the current user’s permissions. The `set` and `path` commands update the environment inherited by those programs for this session.

### Interface

- CMD-style prompt
- Colored terminal output
- In-memory command history in the Python edition
- Built-in `HELP` system
- Cross-platform path and command handling where supported by the host OS

## Installation

### Requirements

- Python **3.8+**
- `psutil` for the packaged installation

Install the project in editable mode:

```bash
git clone https://github.com/amalbijoy/TerminalX.git
cd TerminalX
python -m pip install -e .
```

Then launch:

```bash
terminalx
```

### Run without installation

```bash
python TerminalX.py
```

A direct script launch can still work with reduced functionality when optional system information/process features are unavailable.

## C edition

[TerminalX.c](TerminalX.c) builds with a C11 compiler and the files in [native/](native/). The executable runs without Python or psutil. Build from the repository root.

On Linux or macOS

```bash
cc -std=c11 -Wall -Wextra TerminalX.c -o terminalx-c
./terminalx-c
```

On Windows with MinGW-w64

```powershell
gcc -std=c11 -Wall -Wextra TerminalX.c -o terminalx-c.exe -lws2_32 -liphlpapi -lpsapi
.\terminalx-c.exe
```

Both editions support quoted paths, nested directories, file comparisons, text searches and session variables. For example, try these commands in an empty working directory.

```text
mkdir "notes/drafts"
cd /D "notes/drafts"
touch "first draft.txt"
copy "first draft.txt" "backup.txt"
fc "first draft.txt" "backup.txt"
help grep
```

## Examples

Start TerminalX in the project root and try these commands one at a time.

```text
dir
cd tests
ls
grep "def test_" test_terminalx.py
cd ..
help tasklist
exit
```

`ls` lists the same files as `dir`. The `grep` alias calls `findstr` and prints each matching test definition with its filename and line number.

## Testing

Run the tests from the repository root. The suite covers command dispatch, path handling, text searches, file operations and platform-specific behavior. It uses temporary directories and mocks for destructive operations.

```bash
python -m unittest discover -s tests -v
```

[The comparison tests](tests/test_native.py) compile the C edition and run both prompts in temporary directories. They check the help for every command and alias, compare output and filesystem changes, and check platform-dependent results separately. Without a local C compiler, the native suite is skipped. GitHub Actions requires a compiler on Linux, Windows and macOS and checks the installed Python command outside the checkout.

### Keeping the editions in sync

The Python command registry defines names, aliases, usage and help. After changing it or the version, run `python tools/sync_commands.py` and commit [the generated registry](native/registry.inc). Implement new behavior in both editions and add a comparison test. CI checks the registry with `python tools/sync_commands.py --check` and treats missing cases in the C dispatcher as compile errors.

## Platform notes

TerminalX contains platform-specific behavior for commands such as process inspection, network configuration, console colors, and screen clearing. Results therefore vary between Windows, Linux, and macOS.

The editions use different system libraries. Process names, adapter labels, memory readings, runtime information and operating-system error messages may differ. Python supports full Unicode case folding for searches. C uses the platform's case-insensitive text comparison and file APIs. Use Python for cross-filesystem directory moves and wildcard expansion in Windows directory components.

Pipelines, redirection and shell scripts are outside the built-in command syntax. Prompt colors and window titles depend on terminal support.

## Safety

`rd` and `rmdir` remove only empty directories. They reject recursive deletion. `del` and `rm` can permanently remove multiple files when given an unquoted wildcard pattern. Check the current directory and targets first.

External commands can modify files or terminate processes with your account’s permissions. Run only commands you trust.

## License

GPL-3.0-only. See [LICENSE](LICENSE).
