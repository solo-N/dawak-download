# 3.19, not 3.16: this file reads the lock with string(JSON), which is 3.19
# and later. Declaring 3.16 let an older CMake accept the project and then fail
# on a command it never had.
cmake_minimum_required(VERSION 3.19)

project(dawak VERSION 0.1.11 LANGUAGES CXX)

# --- shared build settings, in one place -------------------------------------
# Every target gets these through dawák_common_settings(); nothing sets its own.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

# CMP0091: the runtime is chosen through CMAKE_MSVC_RUNTIME_LIBRARY, not by
# passing /MD or /MT by hand.
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
# Dynamic CRT on purpose. Qt's own DLLs are built against the shared CRT, so a
# static runtime here would not remove the redistributable requirement on the
# target machine, it would only hide it until the Qt DLLs load. The
# redistributable is documented as a Windows 7 install step in README.md.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

include(CTest)

# --- build inputs -----------------------------------------------------------
# The build reads build-inputs.lock and refuses to run when the lock and the
# actual inputs disagree. "cache" mode requires every archive the lock names to
# be present and to match its recorded SHA-256; "structure" mode checks the
# lock's own consistency and module coverage, which is what a developer without
# a Qt source cache can run. CI fetches first, then configures in cache mode, so
# a build there cannot start on unverified inputs.
set(DAWAK_LOCK_FILE "${CMAKE_CURRENT_SOURCE_DIR}/build-inputs.lock" CACHE FILEPATH "The lock this build is verified against")
set(DAWAK_INPUTS_MODE "structure" CACHE STRING "How hard to verify build-inputs.lock: structure, cache or fetch")
set(DAWAK_INPUTS_CACHE "${CMAKE_BINARY_DIR}/qt-src" CACHE PATH "Where the Qt source archives named by the lock are kept")
set(DAWAK_QT_MODULES Core Gui Widgets Sql Network PrintSupport Svg)
string(REPLACE ";" "," DAWAK_QT_MODULES_CSV "${DAWAK_QT_MODULES}")

# A lock that is not there is a missing file, not a parsing accident: say that,
# with the path, before anything tries to read it. This is the first thing a
# person meets when the source folder was copied without its lock, and the
# sentence has to tell them what to put back.
if(NOT EXISTS "${DAWAK_LOCK_FILE}")
    message(FATAL_ERROR
        "build-inputs.lock is not in ${CMAKE_CURRENT_SOURCE_DIR}.\n"
        "This build checks what it is built from against that file, so it stops here rather than guess.\n"
        "Copy build-inputs.lock from the source repository into that folder, or point DAWAK_LOCK_FILE at it, and configure again.")
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify-inputs.py"
            --lock "${DAWAK_LOCK_FILE}"
            --modules "${DAWAK_QT_MODULES_CSV}"
            --mode "${DAWAK_INPUTS_MODE}"
            --cache "${DAWAK_INPUTS_CACHE}"
            --report "${CMAKE_BINARY_DIR}/build-inputs-report.json"
    RESULT_VARIABLE DAWAK_INPUTS_RESULT
    OUTPUT_VARIABLE DAWAK_INPUTS_OUTPUT
    ERROR_VARIABLE DAWAK_INPUTS_ERROR)
message(STATUS "${DAWAK_INPUTS_OUTPUT}")
if(NOT DAWAK_INPUTS_RESULT EQUAL 0)
    message(FATAL_ERROR "build-inputs.lock and the actual inputs disagree, so this build stops:\n${DAWAK_INPUTS_ERROR}${DAWAK_INPUTS_OUTPUT}")
endif()

file(READ "${DAWAK_LOCK_FILE}" DAWAK_LOCK_JSON)
string(JSON DAWAK_QT_TAG GET "${DAWAK_LOCK_JSON}" qt tag)
# v5.15.3-lts-lgpl -> 5.15.3, so find_package asks for the locked version exactly.
# The commit this build came out of, so the program can say which source it was
# built from and a file published later cannot be mistaken for this one. Asked
# of git at configure time; a build from a folder without git says "unknown"
# rather than claiming a revision it does not have.
set(DAWAK_SOURCE_REVISION "unknown")
execute_process(COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE DAWAK_SOURCE_REVISION
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT DAWAK_SOURCE_REVISION)
    set(DAWAK_SOURCE_REVISION "unknown")
endif()
message(STATUS "source revision: ${DAWAK_SOURCE_REVISION}")

string(REGEX REPLACE "^v" "" DAWAK_QT_VERSION "${DAWAK_QT_TAG}")
string(REGEX REPLACE "-.*$" "" DAWAK_QT_VERSION "${DAWAK_QT_VERSION}")
message(STATUS "build-inputs.lock: Qt ${DAWAK_QT_TAG} (${DAWAK_QT_VERSION}), inputs verified in ${DAWAK_INPUTS_MODE} mode")

# The product build must use the locked baseline exactly. A Linux development
# build may not have it: the locked tag has no official Linux binaries, so
# DAWAK_ALLOW_QT_MISMATCH=ON lets a developer build against another 5.15 and
# prints what it is using. It is off by default and the Windows build never sets
# it, so the product path stays strict.
option(DAWAK_ALLOW_QT_MISMATCH "Build against a Qt other than the locked baseline (Linux development only)" OFF)
if(DAWAK_ALLOW_QT_MISMATCH)
    message(WARNING "DEVELOPMENT BUILD: asking for any Qt 5.15, not the locked baseline ${DAWAK_QT_TAG}. "
                    "This build is not evidence about the product baseline.")
    find_package(Qt5 5.15 REQUIRED COMPONENTS ${DAWAK_QT_MODULES})
else()
    find_package(Qt5 ${DAWAK_QT_VERSION} EXACT REQUIRED COMPONENTS ${DAWAK_QT_MODULES})
endif()
message(STATUS "Qt found: ${Qt5_VERSION}")

# --- one place for the settings every target shares --------------------------
function(dawak_common_settings target)
    target_compile_features(${target} PRIVATE cxx_std_17)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_definitions(${target} PRIVATE
        DAWAK_VERSION="${PROJECT_VERSION}"
        DAWAK_SOURCE_REVISION="${DAWAK_SOURCE_REVISION}"
        DAWAK_QT_TAG="${DAWAK_QT_TAG}")
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive- /Zc:__cplusplus)
    endif()
endfunction()

# Each executable carries its own version resource, generated from the project
# version so it cannot claim a version this build was not configured with.
function(dawak_version_resource target filename description)
    set(DAWAK_RC_FILENAME "${filename}")
    set(DAWAK_RC_DESCRIPTION "${description}")
    set(rc "${CMAKE_CURRENT_BINARY_DIR}/${target}.version.rc")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/version.rc.in" "${rc}" @ONLY)
    target_sources(${target} PRIVATE "${rc}")
endfunction()

# --- targets -----------------------------------------------------------------
# The shared domain. No Qt, no Windows headers, no I/O: it links into both
# executables and knows nothing about how they run.
add_library(dawak_domain STATIC src/domain/version_info.cpp)
target_include_directories(dawak_domain PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
dawak_common_settings(dawak_domain)

# The window. WIN32 subsystem, so it has no console of its own.
add_executable(dawak_gui WIN32
    src/app/main_gui.cpp
    src/data_location.cpp
    # Printing belongs to the window: the data service never prints.
    src/printing/receipt_bitmap.cpp
    src/printing/escpos_encoder.cpp
    src/printing/qt_receipt_printer.cpp
    src/printing/windows_raw_spooler.cpp
    src/printing/spool_job.cpp)
# Network, for the local socket to the service. Never Qt5::Sql: the window has
# no database handle, and a test asserts the built binary cannot reach SQL.
target_link_libraries(dawak_gui PRIVATE dawak_domain Qt5::Widgets Qt5::Network Qt5::PrintSupport)
# The raw route talks to the Windows spooler itself; every other platform
# compiles the same file with a refusal in it instead.
if(WIN32)
    target_link_libraries(dawak_gui PRIVATE winspool)
endif()
dawak_common_settings(dawak_gui)
dawak_version_resource(dawak_gui "dawak_gui.exe" "DAWAK desktop - window")

# The data service. Console subsystem today; it becomes the service later.
add_executable(dawak_data src/service/main_data.cpp src/service/catalogue_import.cpp
                                 src/data_location.cpp)
# This is the only target that links Qt's SQL module, and the only process that
# opens the database for writing.
target_link_libraries(dawak_data PRIVATE dawak_domain Qt5::Core Qt5::Sql Qt5::Network)
dawak_common_settings(dawak_data)
dawak_version_resource(dawak_data "dawak_data.exe" "DAWAK desktop - data service")

# The Arabic rendering smoke test, unchanged in this step.
add_executable(dawak_smoke WIN32 src/main.cpp)
target_link_libraries(dawak_smoke PRIVATE Qt5::Widgets)
dawak_common_settings(dawak_smoke)
dawak_version_resource(dawak_smoke "dawak_smoke.exe" "DAWAK desktop smoke test")

install(TARGETS dawak_gui dawak_data dawak_smoke RUNTIME DESTINATION .)
install(FILES assets/Cairo-Regular.ttf assets/chevron-down.png assets/Inter-Regular.ttf
        assets/Poppins-Regular.ttf assets/Poppins-Medium.ttf assets/Poppins-SemiBold.ttf
        assets/OFL.txt assets/OFL-Poppins.txt assets/FONTS.md DESTINATION assets)
install(FILES README.md DESTINATION .)

# --- tests -------------------------------------------------------------------
# CTest runs these; CI runs CTest and fails the job when any of them fails.
if(BUILD_TESTING)
    add_executable(domain_version_test tests/unit/domain_version_test.cpp)
    target_link_libraries(domain_version_test PRIVATE dawak_domain)
    target_include_directories(domain_version_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    dawak_common_settings(domain_version_test)
    add_test(NAME domain.version COMMAND domain_version_test)

    # Which folder the shop's data comes from when an older AppImage left one.
    add_executable(data_folder_test tests/unit/data_folder_test.cpp
                                   src/data_location.cpp)
    target_include_directories(data_folder_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(data_folder_test PRIVATE Qt5::Core)
    dawak_common_settings(data_folder_test)
    add_test(NAME data.folder COMMAND data_folder_test)

    add_executable(cards_test tests/unit/cards_test.cpp)
    target_include_directories(cards_test PRIVATE
                               ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(cards_test PRIVATE Qt5::Core)
    dawak_common_settings(cards_test)
    add_test(NAME wording.cards COMMAND cards_test)

    add_executable(counts_test tests/unit/counts_test.cpp)
    target_include_directories(counts_test PRIVATE
                               "${CMAKE_CURRENT_SOURCE_DIR}/include"
                               "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(counts_test PRIVATE Qt5::Core)
    dawak_common_settings(counts_test)
    add_test(NAME wording.counts COMMAND counts_test)

    # The two cells of the quantity column, read where they are decided. The
    # stock list once showed "Pack 17, Piece 0" over a panel that said "on the
    # shelf: 17 pieces" for the same medicine.
    add_executable(grid_units_test tests/unit/grid_units_test.cpp)
    target_include_directories(grid_units_test PRIVATE
                               "${CMAKE_CURRENT_SOURCE_DIR}/include"
                               "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    dawak_common_settings(grid_units_test)
    add_test(NAME grid.units COMMAND grid_units_test)

    # Printing, checked where it can be checked: the dots and the bytes, on a
    # machine with no printer and no Windows.
    add_executable(printing_bitmap_test tests/printing/receipt_bitmap_test.cpp
                                       src/printing/receipt_bitmap.cpp)
    target_include_directories(printing_bitmap_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(printing_bitmap_test PRIVATE Qt5::Gui)
    dawak_common_settings(printing_bitmap_test)
    add_test(NAME printing.bitmap COMMAND printing_bitmap_test)

    # The spooler sequence and the bitmap checks, on a machine with no Windows
    # and no printer: a stand-in spooler that refuses the page, refuses the
    # document, stops half way, and never answers at all.
    add_executable(printing_spool_test tests/printing/spool_job_test.cpp
                                       src/printing/spool_job.cpp
                                       src/printing/escpos_encoder.cpp
                                       src/printing/receipt_bitmap.cpp)
    target_include_directories(printing_spool_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(printing_spool_test PRIVATE Qt5::Gui)
    dawak_common_settings(printing_spool_test)
    add_test(NAME printing.spool COMMAND printing_spool_test)

    add_executable(printing_escpos_test tests/printing/escpos_encoder_test.cpp
                                       src/printing/escpos_encoder.cpp
                                       src/printing/receipt_bitmap.cpp)
    target_include_directories(printing_escpos_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(printing_escpos_test PRIVATE Qt5::Gui)
    dawak_common_settings(printing_escpos_test)
    add_test(NAME printing.escpos COMMAND printing_escpos_test)

    add_test(NAME targets.gui_starts
             COMMAND ${CMAKE_COMMAND}
                     -DEXE=$<TARGET_FILE:dawak_gui>
                     -DLOGNAME=dawak_gui
                     -DARGS=--screenshot=${CMAKE_CURRENT_BINARY_DIR}/start-gui/window.png
                     -DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/start-gui
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/targets_start.cmake)
    set_tests_properties(targets.gui_starts PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1")

    # The strip that says the data is not being saved, proved by taking the data
    # process away and giving it back. It needs a screen and a mouse, so it
    # skips itself on a machine without them.
    add_test(NAME gui.offline_strip
             COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/gui/offline_strip.sh
                     ${CMAKE_CURRENT_BINARY_DIR}
                     ${CMAKE_CURRENT_BINARY_DIR}/offline-strip)
    set_tests_properties(gui.offline_strip PROPERTIES TIMEOUT 120)

    add_test(NAME targets.data_starts
             COMMAND ${CMAKE_COMMAND}
                     -DEXE=$<TARGET_FILE:dawak_data>
                     -DLOGNAME=dawak_data
                     -DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/start-data
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/targets_start.cmake)

    # The window's own side of the wire, against a service that answers badly
    # on purpose: in two pieces, late, with a refusal, cut off, or not at all.
    add_executable(fake_service tests/integration/fake_service.cpp)
    target_include_directories(fake_service PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(fake_service PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(fake_service)

    add_executable(service_client_test tests/integration/service_client_test.cpp)
    target_include_directories(service_client_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(service_client_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(service_client_test)
    add_test(NAME service.client
             COMMAND service_client_test
                     --fake $<TARGET_FILE:fake_service>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-client)
    set_tests_properties(service.client PROPERTIES TIMEOUT 180)

    # The same attempt arriving twice: one sale, one return, one receipt number.
    add_executable(idempotency_test tests/integration/idempotency_test.cpp)
    target_include_directories(idempotency_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(idempotency_test PRIVATE Qt5::Core Qt5::Network Qt5::Sql)
    dawak_common_settings(idempotency_test)
    add_test(NAME service.idempotency
             COMMAND idempotency_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-idempotency)
    set_tests_properties(service.idempotency PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    # The rest of the review's list: prices that are not nothing, totals that
    # fit, counts applied once, a backup that was counted, the schema and its
    # record landing together, and a printed receipt that stays printed.
    add_executable(integrity_test tests/integration/integrity_test.cpp)
    target_include_directories(integrity_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(integrity_test PRIVATE Qt5::Core Qt5::Network Qt5::Sql)
    dawak_common_settings(integrity_test)
    add_test(NAME service.integrity
             COMMAND integrity_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-integrity)
    set_tests_properties(service.integrity PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    # Why the data service would not start: a damaged database and a folder it
    # cannot write are different faults and must not read the same.
    add_executable(startup_failure_test tests/integration/startup_failure_test.cpp)
    target_include_directories(startup_failure_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(startup_failure_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(startup_failure_test)
    add_test(NAME service.startup_failure
             COMMAND startup_failure_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-startup-failure)
    set_tests_properties(service.startup_failure PROPERTIES TIMEOUT 180)

    add_executable(service_boundary_test tests/integration/service_boundary_test.cpp)
    target_include_directories(service_boundary_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(service_boundary_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(service_boundary_test)
    add_test(NAME service.boundary
             COMMAND service_boundary_test
                     --service $<TARGET_FILE:dawak_data>
                     --gui $<TARGET_FILE:dawak_gui>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-boundary)
    set_tests_properties(service.boundary PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(sale_test tests/integration/sale_test.cpp)
    target_include_directories(sale_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(sale_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(sale_test)
    add_test(NAME service.sale
             COMMAND sale_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-sale)
    set_tests_properties(service.sale PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(payment_test tests/integration/payment_test.cpp)
    target_include_directories(payment_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(payment_test PRIVATE Qt5::Core Qt5::Network Qt5::Sql)
    dawak_common_settings(payment_test)
    add_test(NAME service.payments
             COMMAND payment_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-payments)
    set_tests_properties(service.payments PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(stock_test tests/integration/stock_test.cpp)
    target_include_directories(stock_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(stock_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(stock_test)
    add_test(NAME service.stock
             COMMAND stock_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-stock)
    set_tests_properties(service.stock PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(customer_test tests/integration/customer_test.cpp)
    target_include_directories(customer_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(customer_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(customer_test)
    add_test(NAME service.customers
             COMMAND customer_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-customers)
    set_tests_properties(service.customers PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(supplier_test tests/integration/supplier_test.cpp)
    target_include_directories(supplier_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(supplier_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(supplier_test)
    add_test(NAME service.suppliers
             COMMAND supplier_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-suppliers)
    set_tests_properties(service.suppliers PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(finance_test tests/integration/finance_test.cpp)
    target_include_directories(finance_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(finance_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(finance_test)
    add_test(NAME service.finance
             COMMAND finance_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-finance)
    set_tests_properties(service.finance PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    # The drawer: cash apart from card, and a figure that could not be read
    # reported as an error instead of a plausible zero.
    add_executable(finance_money_test tests/integration/finance_money_test.cpp)
    target_include_directories(finance_money_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    # Sql here only to break the database behind the service's back, which is
    # how the test reaches the failure path without a fake service.
    target_link_libraries(finance_money_test PRIVATE Qt5::Core Qt5::Network Qt5::Sql)
    dawak_common_settings(finance_money_test)
    add_test(NAME service.finance_money
             COMMAND finance_money_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-finance-money)
    set_tests_properties(service.finance_money PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(purchase_test tests/integration/purchase_test.cpp)
    target_include_directories(purchase_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(purchase_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(purchase_test)
    add_test(NAME service.purchasing
             COMMAND purchase_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-purchasing)
    set_tests_properties(service.purchasing PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(reports_test tests/integration/reports_test.cpp)
    target_include_directories(reports_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(reports_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(reports_test)
    add_test(NAME service.reports
             COMMAND reports_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-reports)
    set_tests_properties(service.reports PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(delivery_test tests/integration/delivery_test.cpp)
    target_include_directories(delivery_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(delivery_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(delivery_test)
    add_test(NAME service.delivery
             COMMAND delivery_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-delivery)
    set_tests_properties(service.delivery PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(staff_test tests/integration/staff_test.cpp)
    target_include_directories(staff_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(staff_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(staff_test)
    add_test(NAME service.staff
             COMMAND staff_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-staff)
    set_tests_properties(service.staff PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(settings_test tests/integration/settings_test.cpp)
    target_include_directories(settings_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(settings_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(settings_test)
    add_test(NAME service.settings
             COMMAND settings_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-settings)
    set_tests_properties(service.settings PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(export_test tests/integration/export_test.cpp)
    target_include_directories(export_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(export_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(export_test)
    add_test(NAME service.export
             COMMAND export_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-export)
    set_tests_properties(service.export PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(dayclose_test tests/integration/dayclose_test.cpp)
    target_include_directories(dayclose_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(dayclose_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(dayclose_test)
    add_test(NAME service.dayclose
             COMMAND dayclose_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-dayclose)
    set_tests_properties(service.dayclose PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(supplier_balance_test tests/integration/supplier_balance_test.cpp)
    target_include_directories(supplier_balance_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(supplier_balance_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(supplier_balance_test)
    add_test(NAME service.supplierbalance
             COMMAND supplier_balance_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-supplierbalance)
    set_tests_properties(service.supplierbalance PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(customer_credit_test tests/integration/customer_credit_test.cpp)
    target_include_directories(customer_credit_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(customer_credit_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(customer_credit_test)
    add_test(NAME service.customercredit
             COMMAND customer_credit_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-customercredit)
    set_tests_properties(service.customercredit PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(purchase_return_test tests/integration/purchase_return_test.cpp)
    target_include_directories(purchase_return_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(purchase_return_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(purchase_return_test)
    add_test(NAME service.purchasereturn
             COMMAND purchase_return_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-purchasereturn)
    set_tests_properties(service.purchasereturn PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(stock_take_test tests/integration/stock_take_test.cpp)
    target_include_directories(stock_take_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(stock_take_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(stock_take_test)
    add_test(NAME service.stocktake
             COMMAND stock_take_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-stocktake)
    set_tests_properties(service.stocktake PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(backup_test tests/integration/backup_test.cpp)
    target_include_directories(backup_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(backup_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(backup_test)
    add_test(NAME service.backup
             COMMAND backup_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-backup)
    set_tests_properties(service.backup PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_executable(templates_test tests/integration/templates_test.cpp)
    target_include_directories(templates_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(templates_test PRIVATE Qt5::Core Qt5::Network)
    dawak_common_settings(templates_test)
    add_test(NAME service.templates
             COMMAND templates_test
                     --service $<TARGET_FILE:dawak_data>
                     --work ${CMAKE_CURRENT_BINARY_DIR}/service-templates)
    set_tests_properties(service.templates PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        TIMEOUT 180)

    add_test(NAME smoke
             COMMAND dawak_smoke --selftest ${CMAKE_CURRENT_BINARY_DIR}/selftest
                     --font ${CMAKE_CURRENT_SOURCE_DIR}/assets/Cairo-Regular.ttf)
    set_tests_properties(smoke PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endif()
