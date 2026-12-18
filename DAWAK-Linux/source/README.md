# DAWAK desktop (Windows 7) - build pipeline

## خطوات البناء · Build steps

### بالعربية

البرنامج مكتوب بـ C++ مع Qt 5.15. البناء يحتاج إلى Qt 5.15 مع الوحدات
`Core, Gui, Widgets, Sql, Network, PrintSupport, Svg`، وإلى CMake 3.16 أو أحدث،
وإلى مترجم يدعم C++17.

    cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/المسار/إلى/Qt/5.15.2/gcc_64
    cmake --build build-linux -j4

النتيجة برنامجان: `build-linux/dawak_gui` و`build-linux/dawak_data`. يجب أن يبقى
الاثنان في مجلد واحد، لأن النافذة تشغّل خدمة البيانات من المجلد الذي فيه هي.

للتشغيل:

    ./dawak_gui --data-dir /مجلد/بيانات/الصيدلية

مجلد البيانات يُنشأ إن لم يكن موجودًا، وفيه قاعدة البيانات وملف خدمة البيانات.
وللاختبار:

    cd build-linux && ctest

ولتغليف البرنامج في ملف واحد يعمل على جهاز لينكس آخر:

    packaging/linux/make-appimage.sh build-linux DAWAK-x86_64.AppImage

### In English

The same steps, in English. The program is C++ with Qt 5.15. Building it needs
Qt 5.15 (Core, Gui, Widgets, Sql, Network, PrintSupport, Svg), CMake 3.16 or
newer, and a C++17 compiler.

    cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/5.15.2/gcc_64
    cmake --build build-linux -j4

That gives two programs: `build-linux/dawak_gui` and `build-linux/dawak_data`.
Both have to stay in one folder, because the window starts the data process from
the folder it is in.

To run:

    ./dawak_gui --data-dir /path/to/the/shop/data

The data folder is created if it is not there, and holds the database and the
data service's token. To test:

    cd build-linux && ctest

To pack it into one file that runs on another Linux machine:

    packaging/linux/make-appimage.sh build-linux DAWAK-x86_64.AppImage

## What this repository is now

The DAWAK pharmacy desktop program: C++ with Qt 5.15. Two executables and one
shared domain library.

- `dawak_service` - the data process. It owns the SQLite database, migrates its
  schema on start, and answers commands on a socket (`search`, `post_sale`,
  `get_sale`, `void_sale`, `return_sale`, `sale_summary`, `ping`).
- `dawak_gui` - the shop screen. It starts the service, then talks to it. The
  sale screen, the void, the return and the receipt PDF all go through the
  service; nothing writes to the database from the window.

### Build (Linux, Qt 5.15)

    cmake -S . -B build -DCMAKE_PREFIX_PATH=<path to Qt 5.15>
    cmake --build build --parallel 2

### Test

    cd build && QT_QPA_PLATFORM=offscreen ctest

Six tests: domain unit tests, the service boundary (a bad request must not
change anything), and an integration test that sells, voids, returns, restarts
and reads the day back.

### Run

    build/src/app/dawak_gui --data-dir /path/to/data --section pos

`--section` picks the screen (`dashboard`, `pos`, or a section id). The till's
keys: F completes the sale, F7 saves the receipt PDF, F8 voids the sale, F9
returns items.

### What the captures were taken on, and the one sentence with no capture

Every screenshot of the program was taken at 1024x768 on Linux against Qt
**5.15.2** (`/home/sandbox/Qt/5.15.2/gcc_64`, configured with
`DAWAK_ALLOW_QT_MISMATCH=ON`; without that flag CMake demands the pinned
`v5.15.3-lts-lgpl` exactly and refuses 5.15.2). The approved baseline is
5.15.3-lts-lgpl, so a capture proves the screen on 5.15.2, one patch before the
pin, and never on the pinned baseline itself. The same screens need one pass on
5.15.3 before anything is called verified there.

One sentence on the till's batches panel has no capture behind it. When the
service does not answer `preview_allocation`, the panel names the medicine and
says its batches could not be read, rather than claiming it has none. Forcing
that needs the service to fail on one call while the rest of the till keeps
working, so it is proved in the Windows 7 pass, where the service is started and
stopped anyway. Every other branch of that panel is captured: a medicine with
boxes shows them, a medicine not counted in boxes says so, and a medicine
counted with no boxes says it has none.

The section below describes the Windows CI and Arabic-rendering proof that
came before the application and still lives in `tools/` and `assets/`.

The Windows desktop pharmacy system: C++ with Qt 5.15.2, built on GitHub Actions
Windows runners. This repository is a toolchain and rendering proof, not the
application. It exists to make the build chain real, and to fail loudly, before
any product code goes into it.

## Open wording issue, recorded for whoever works next

The till's status line uses "الباقي" for two different things: the change handed
to the customer ("والباقي 338.00") and the amount still owed on an invoice after
a partial return ("والباقي قائم"). On one line they read as the same word twice.
When that sentence builder is next touched, the change should take its own word
("الفكة" or "الباقي للعميل") and the outstanding balance should be "المتبقي على
الفاتورة". Not fixed yet, on purpose: it is a wording decision, not a defect.

## What is here now

`src/main.cpp` is a smoke test, not the app. It opens a Qt window with Arabic
text, renders it offscreen, saves a PNG, writes `selftest.log` as it goes, and
exits 0 only when all of these hold:

1. the bundled Arabic face (`assets/Cairo-Regular.ttf`, SIL OFL) loads, and the
   font Qt actually resolves for the text is that face, with the Arabic letters
   in it - there is no fallback to a machine font, because a fresh Windows 7 and
   a CI runner do not agree on which Arabic fonts they have;
2. the Arabic line is shaped, checked twice: joined width against the sum of the
   separate letters (a heuristic, and labelled as one in the log), and a pixel
   check - seven dotless letters that join on both sides (ح ع ص س ل م ه) are
   drawn, and the number of separate ink shapes is counted, which is one when
   they join and seven when they do not, with an ink-area and ink-box condition
   so a half-drawn word cannot pass. A glyph count would not work as a shaping
   test: shaping substitutes a contextual glyph per letter, it does not merge
   them, so the count stays equal either way;
3. the Arabic label itself puts ink on the page (measured on the label alone, so
   the English line cannot make it pass);
4. the window was rendered and saved as a PNG, from the same pixmap that was
   measured.

Bad command lines fail instead of guessing: an unknown argument, a missing value
or a missing output directory exits 2 with a usage line, and a `--font` path that
does not exist exits 5 rather than quietly finding another copy.

The application sets right-to-left layout direction once at startup, and enables
high-DPI scaling before the QApplication exists. The workflow pins
`QT_SCALE_FACTOR=1` so the pixel thresholds and the screenshot size do not drift
with the runner image.

## The workflow

`.github/workflows/windows-build.yml`, on every push to `main`:

1. installs Qt 5.15.2 (`win64_msvc2019_64`) on a `windows-2022` runner;
2. requires the MSVC 2019 toolset (`v142`): it is selected explicitly, and the
   build stops if the runner image does not have it, rather than silently
   switching compilers;
3. builds Release x64 with CMake;
4. reads `CMAKE_CXX_COMPILER_VERSION` back out of `CMakeFiles` and fails if the
   compiler that built the binary is not the one that was asked for - the check
   runs in both directions;
5. runs the CTest suite (`ctest --test-dir build -C Release`);
6. packages with `cmake --install` (the install rules in `CMakeLists.txt`) plus
   `windeployqt`, then copies `qoffscreen.dll` by hand because nothing in the
   program names that plugin and `windeployqt` only deploys plugins it can see
   referenced;
7. runs the smoke test **on the packaged folder**, so deployment is tested and
   not just compilation;
8. uploads two artifacts (`dawak-smoke-win64` and `selftest-evidence`) and writes
   the test log into the job summary.

The workflow has read-only repository permission and does not commit anything.
Dispatching it with `dump_image` prints the screenshot as base64 in the job
summary, which is how the image is read without a signed-in artifact download.

The executable carries a version resource (`src/version.rc`, 0.0.4.0) and the
project has a `VERSION`, so the exe can be identified on a shop machine.

## Installing on Windows 7

The app folder is not enough on a clean Windows 7 SP1 machine. Install, in this
order:

1. Windows 7 SP1.
2. The Universal C Runtime update, **KB2999226** - Qt 5.15 needs the UCRT.
3. The **Microsoft Visual C++ 2015-2022 redistributable** (x64). The runtime is
   deliberately dynamic here: Qt's own DLLs are built against the shared CRT, so
   a statically linked runtime would not remove this requirement, it would only
   hide it until the Qt DLLs load.
4. The app folder from the `dawak-smoke-win64` artifact.

The smoke test logs `visual c++ runtime (vcruntime140.dll)` as `beside the exe`,
`in System32` or `NOT FOUND`. That is a presence check only: it does not prove
the runtime loads, and proving that is not this test's job.



## The shape of the project

Three targets, and one place for the settings they share:

| Target | What it is |
| --- | --- |
| `dawak_domain` | A static library with no Qt, no Windows headers and no I/O. It links into both executables. Almost empty today on purpose. |
| `dawak_gui` | The window (WIN32 subsystem). Starts, writes one line to its log, exits cleanly. Holds no database handle. |
| `dawak_data` | The data service (console subsystem today). Starts, writes one line, exits cleanly. It will hold the only writable connection. |

Every target gets the same C++ standard, warnings (`/W4 /utf-8 /permissive-`),
runtime policy (dynamic CRT, chosen through `CMAKE_MSVC_RUNTIME_LIBRARY`), version
definitions and its own generated version resource through
`dawak_common_settings()` and `dawak_version_resource()` in `CMakeLists.txt`.

## Qt is built from source, in CI, from the lock

Decision (2026-12-16): CI builds Qt 5.15.3 from the archives the lock names,
rather than linking prebuilt binaries. The compiled Qt is cached on the lock's
own hashes, so:

- every push verifies the inputs and restores the compiled Qt from cache;
- the source build runs only on a cache miss or when `build-inputs.lock` changes;
- one build therefore proves the baseline is buildable from the lock, without
  paying for the build on every push.

Both architectures are built: x64 and x86 (`-A x64` and `-A Win32`), each with the
v142 toolset. The job fails loudly when the runner has no v142 rather than
skipping the architecture.

## Tests gate the build

CTest runs four tests: `domain.version`, `targets.gui_starts`,
`targets.data_starts` and the Arabic `smoke` test. CI runs CTest and fails the job
when any test fails. That gate was proved by breaking it: a branch with a
deliberately failing check in `tests/unit/domain_version_test.cpp` turned the run
red, and removing it turned it green (run links in the project record).

## Build inputs are locked

`build-inputs.lock` names every input the build may use, by immutable identity:
the Qt tag (`v5.15.3-lts-lgpl`), the commit each source archive was taken from,
the archive URL and its SHA-256, the patch manifest with its own hash, the
compiler and toolset, the build image, and the x86 and x64 configurations. Every
value in it was fetched and hashed when it was written.

`tools/verify-inputs.py` reads only the lock and proves it is enough:

```
python tools/verify-inputs.py --modules Core,Gui,Widgets,Sql,Network,PrintSupport,Svg --mode structure
python tools/verify-inputs.py --modules Core,Gui,Widgets,Sql,Network,PrintSupport,Svg --mode fetch --cache .cache/qt-src
```

- `structure` checks the lock's own consistency and that the module list matches
  the build's, in both directions.
- `cache` requires every named archive to be present and to match its SHA-256; a
  missing archive is a failure, not a skip.
- `fetch` downloads each input and verifies it.

CMake runs the verifier at configure time (`-DDAWAK_INPUTS_MODE=cache` in CI) and
**stops the build** when the lock and the inputs disagree. CI proves that: a
scratch copy of the lock with one character of one hash changed is rejected by
the verifier and by `cmake` configure, and the job fails if either accepts it.

The lock names the baseline the product will be built from. The smoke test still
links prebuilt Qt 5.15.2 binaries, because compiling the baseline from source is
Stage 3.1 work; the lock says so in its `interim_note`.

## Qt version: what is built here, and what was approved

This pipeline builds Qt **5.15.2** binaries, because that is what the official
installer and aqtinstall ship. The architecture's approved baseline is
**Qt 5.15.3-lts-lgpl built from pinned source with a patch manifest**
(TECHNOLOGY_AND_LICENSE_DECISIONS.md section 8.1 says why not 5.15.2). So a green
build here proves the toolchain and Arabic rendering on a modern Windows at
5.15.2, not at the approved baseline. Moving to the pinned-source 5.15.3 build is
Stage 3.1 work.

## What this proves, and what it does not

Proves: Qt 5.15 + MSVC 2019 + CMake work on a free GitHub runner, the code
compiles from a clean machine, the installed folder runs, and Arabic text renders
and shapes.

Does not prove: that the exe runs on Windows 7. GitHub's runners are Windows
Server 2022 and later, and a self-hosted runner cannot be Windows 7 either
(GitHub supports Windows 10/11 and Server 2016+). The Windows 7 test happens on
a real Windows 7 machine, with the install steps above.

## Build locally

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T v142 -DCMAKE_PREFIX_PATH=C:\Qt\5.15.2\msvc2019_64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist\dawak-smoke
```

## Development builds on Linux, and a cross-compiled .exe

Neither of these is the product build. Both exist so the code and the tests can
be run without a Windows runner, and both print a warning that says so. The
product build is the Windows workflow above: MSVC v142, Qt built from the locked
sources.

**Native Linux build.** The locked baseline v5.15.3-lts-lgpl has no official
Linux binaries, so a Linux build asks CMake for any Qt 5.15:

```
python3 -m pip install --user aqtinstall
python3 -m aqt install-qt linux desktop 5.15.2 gcc_64 --outputdir ~/Qt
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH=~/Qt/5.15.2/gcc_64 \
      -DDAWAK_ALLOW_QT_MISMATCH=ON -DDAWAK_INPUTS_MODE=structure
cmake --build build-linux --parallel
cd build-linux && QT_QPA_PLATFORM=offscreen ctest --output-on-failure
```

`DAWAK_ALLOW_QT_MISMATCH` defaults to OFF. Turning it on prints "DEVELOPMENT
BUILD: asking for any Qt 5.15, not the locked baseline" at configure time and
changes nothing about the Windows path.

To see the window itself rather than the offscreen render:

```
cd build-linux && xvfb-run -a -s "-screen 0 760x480x24" bash -c \
  './dawak_gui & sleep 3; scrot -o /tmp/window.png; kill %1'
```

`dawak_gui --screenshot <path>` renders the same window to a PNG and exits, which
is what the `targets.gui_starts` test drives.

**Cross-compiled Windows build, from Linux, with mingw-w64.** This produces a
real PE32+ .exe and a runnable folder, using a Linux-hosted mingw-w64 GCC 10.2
(Debian packages, extracted without root) and Qt's official `win64_mingw81`
binaries:

```
cmake -S . -B build-win -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=tools/mingw-cross-toolchain.cmake \
      -DCMAKE_PREFIX_PATH=~/Qt-win/5.15.2/mingw81_64 \
      -DDAWAK_ALLOW_QT_MISMATCH=ON -DDAWAK_INPUTS_MODE=structure \
      -DCMAKE_RC_FLAGS="-I<mingw>/x86_64-w64-mingw32/include -D_WIN32"
cmake --build build-win --parallel
```

Two quirks are load-bearing. The `.rc` resource files include `windows.h`, so
`CMAKE_RC_FLAGS` needs the mingw include directory, and `windres` does not define
`_WIN32` on its own, so the define has to be passed or `_mingw.h` stops the
resource compile with "Only Win32 target is supported!".

What this does not prove: the .exe has never been executed. No Windows machine
and no Wine was available where it was built, so it is a successful compile and
link, not a running program. The mingw objects are GCC 10.2 and Qt's DLLs are
GCC 8.1; every mangled C++ symbol the executable imports is exported by the
`libstdc++-6.dll` that ships with those Qt binaries, which is a static check,
not a run. Nothing about Windows 7 follows from it either.

## Payments

A sale carries a list of payments (`sale_payments`), one row per payment: the
part of the total it covers, what the customer handed over, and the change that
came back. A customer can pay part in cash and part on a card, so the list is
the record; the three columns on `sales` (`payment_method`,
`amount_received_piasters`, `change_piasters`) are its summary, kept and still
written, so anything reading a sale recorded before the change sees the same
keys with the same numbers.

The rules are the service's, not the window's: the amounts must come to the sale
total exactly; a card row is for exactly its own amount, because a card cannot
give change; change exists only on a cash row; the same method twice is refused
(one drawer, one terminal); a card above the total is refused. Every refusal
names its reason and writes nothing. Migration 6 backfills one cash row per sale
recorded before it, from those columns, and is safe to run again.

**A refund goes back the way the money came.** The shop takes cards, so a return
or a void of a card sale is refunded over the terminal, not out of the drawer.
The split is stored with the reversal (`sale_returns.refund_card_piasters` and
`refund_cash_piasters`, and the same two columns on `sale_voids`) and printed on
the slip, because a customer who paid half on a card and half in cash is owed
each half back the way it was paid. On a mixed sale the card is refunded first,
up to what it was actually charged and less whatever an earlier return already
put back on it: a card cannot give back more than it took, and the rest of the
refund is cash. A sale paid wholly in cash refunds wholly in cash.

The return dialog says the route before the cashier commits - how much room is
left on the card - and the slip names both parts. Migration 11 adds the four
columns, defaulting to 0, so a reversal recorded before it reads as a cash
refund and nothing is rewritten.

## Stock and expiry

A medicine's quantity and its expiry belong to a lot (`stock_lots`), not to the
medicine: two boxes of the same medicine can expire months apart, and a pharmacy
sells the box that expires first. `stock_movements` names the lot it moved, so a
return and a void put the units back into the box they came out of instead of
inventing a date for them.

**Untracked until counted.** A medicine with no lot has never been counted and
sells freely, exactly as it did before the shelf existed - a program that refuses
to sell a medicine because nobody has counted it yet is a program the shop turns
off on the first morning. Once a lot exists the count is the truth: a sale that
would take more than the shelf holds is refused (`out-of-stock`), a medicine
whose only stock has expired is refused with its own reason (`stock-expired`)
before the customer is charged, and allocation takes the nearest expiry first
and never touches a passed date. An uncounted medicine takes nothing off a shelf
that does not exist.

The Inventory screen (المخزون) is where counting happens: search a medicine, type
the quantity and the date, add. It shows how much of the catalogue is counted,
and the dashboard repeats that number, so the gap is something the shop watches
go down rather than something hidden in a table. A sale of a counted medicine
that takes its last unit says so quietly on the till.

## Staff accounts

Open **Employees** and create the first owner account with a name and PIN. No
staff members or PINs are preloaded. After the first owner is saved, staff
sign-in is required by default. The owner can change **Require staff sign-in
before selling** in Settings. With it off, a signed-out person can use Selling,
but they cannot manage employees or open the other pages. An unsigned sale has
no staff account recorded. Older sales are not assigned to anyone retroactively.

Sign in with an active account from the header. A signed-in sale records that
account's ID. PINs are masked and never returned by the service; an owner can
replace a forgotten PIN. Deactivate a former employee instead of losing the link
to their sales. The last active owner cannot be deactivated or demoted.

Under **Role permissions**, the owner can change which pages pharmacists and
assistants may use. By default, pharmacists have access to all pages except
Employees and Settings; assistants have Selling, Products, Stock, Customers and
Delivery. Employees remains owner-only. The owner always retains full access.

These controls are for people sharing Dawak at a till. They are not a substitute
for securing the Windows account and restricting access to Dawak's local data.
