# DAWAK desktop, source

The pharmacy program for a desktop machine: C++ with Qt 5.15. Two programs and
one shared library.

- `dawak_data` - the data process. It owns the SQLite database, migrates the
  schema when it starts, and answers commands on a socket.
- `dawak_gui` - the shop screen. It starts the data process from its own folder
  and talks to it; nothing writes to the database from the window.

## خطوات البناء · Build steps

### بالعربية

البرنامج مكتوب بـ C++ مع Qt 5.15. البناء يحتاج إلى Qt 5.15 (الوحدات: Core وGui
وWidgets وSql وNetwork وPrintSupport وSvg)، وإلى CMake 3.16 أو أحدث، وإلى مترجم
يدعم C++17.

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



Needs Qt 5.15 (Core, Gui, Widgets, Sql, Network, PrintSupport, Svg), CMake 3.16
or newer, and a C++17 compiler.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/5.15.2/gcc_64
    cmake --build build -j4

That gives `build-linux/dawak_gui` and `build-linux/dawak_data` (or `build/`,
whichever directory you named). The two must stay in the same folder: the window
starts the data process from beside itself.

## Test

    cd build && ctest

## Run

    ./dawak_gui --data-dir /path/to/a/folder

The data folder is created if it does not exist. The window starts the data
process itself.

## Packing it into one file (Linux)

    packaging/linux/make-appimage.sh build-linux DAWAK-x86_64.AppImage

See `packaging/linux/README.md` for what that needs.

## What is not here

- No medicine catalogue, no prices, no shop data. The program ships empty and
  the shop's catalogue is imported into its own database on the machine.
- No credentials of any kind.
- No build output.
