# TerminalX

A Python terminal environment inspired by Windows CMD, with cross-platform aliases, built-in system tools, and a fallback path for external commands.

## What it is

The main application is [TerminalX.py](TerminalX.py). A separate [C edition](#c-edition) provides a smaller set of built-in commands.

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
- Command history during the current process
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

[TerminalX.c](TerminalX.c) runs independently of the Python package. It supports directory navigation and listing, reading files, basic host information and built-ins such as `echo`, `help` and `exit`. Use `help` in the C prompt to see the available commands.

On Linux or macOS, build and start it with

```bash
cc -std=c11 -Wall -Wextra TerminalX.c -o terminalx-c
./terminalx-c
```

On Windows with MinGW, use `gcc TerminalX.c -o terminalx-c.exe -lws2_32`.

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

GitHub Actions runs the tests on Linux, Windows and macOS. It also starts the installed `terminalx` command outside the checkout.

## Platform notes

TerminalX contains platform-specific behavior for commands such as process inspection, network configuration, console colors, and screen clearing. Results therefore vary between Windows, Linux, and macOS.

Pipelines, redirection and shell scripts are outside the built-in command syntax. Prompt colors and window titles depend on terminal support.

## Safety

`rd` and `rmdir` remove only empty directories. They reject recursive deletion. `del` and `rm` can permanently remove multiple files when given an unquoted wildcard pattern. Check the current directory and targets first.

External commands can modify files or terminate processes with your account’s permissions. Run only commands you trust.

## License

GPL-3.0-only. See [LICENSE](LICENSE).
