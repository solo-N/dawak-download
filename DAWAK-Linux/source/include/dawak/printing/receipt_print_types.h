// Printing a receipt on a thermal roll, in the shop.
//
// The receipt is drawn once by the program's own receipt renderer - the same
// drawing that makes the PDF and the preview - and that one drawing is what
// both backends print. There is no second layout for a printer, so the paper in
// the shop and the paper in the file cannot drift apart.
//
// Two backends, and the difference matters to the shop:
//
//   WindowsDriver - the printer's own Windows driver, through QPrinter. The
//                   default, because it needs nothing but a working driver.
//   EscPosRaw     - the spooler is handed the raw bytes of a raster image. Used
//                   only for a printer model whose command set has been tested
//                   by hand and written into its profile.
//
// Neither backend is a fallback for the other. A failed print is reported as a
// failure and the operator decides whether to print again: the spooler may
// already hold the job, and printing it twice costs paper and looks like theft
// to a customer standing at the counter.
#pragma once

#include <QString>

namespace dawak::printing {

enum class Backend {
    WindowsDriver, // QPrinter and the installed driver
    EscPosRaw,     // raster bytes straight into the print queue
};

enum class PaperWidth {
    Mm58,
    Mm80,
};

// The raster command the printer implements. Which one is right is a fact about
// the model, taken from its manual and proved on its paper - never guessed.
enum class RasterCommand {
    GsV0,    // GS v 0 m xL xH yL yH  (raster bit image)
    EscStar, // ESC * m nL nH        (24-dot column image)
};

enum class CutMode {
    None,
    Full,
    Partial,
};

// One printer, as the shop has it. Machine-specific settings live here and in
// the local settings file, never in the pharmacy's own records.
struct PrinterProfile {
    Backend backend = Backend::WindowsDriver;
    QString queueName;          // the Windows printer queue, exactly as Windows names it
    PaperWidth paper = PaperWidth::Mm80;
    int resolutionDpi = 203;    // 203 is the common thermal head; the profile carries the real number
    int printableDots = 0;      // measured or documented width of the print head, in dots
    RasterCommand raster = RasterCommand::GsV0;
    CutMode cut = CutMode::None;
    int feedLines = 3;
    int threshold = 160;        // grey below this becomes a dot

    bool isComplete() const { return !queueName.trimmed().isEmpty(); }
    int nominalWidthMm() const { return paper == PaperWidth::Mm58 ? 58 : 80; }
};

// What happened, in the words the shop needs: whether the spooler took the job,
// which backend took it, and - only ever by looking at the paper - whether it
// came out.
struct PrintOutcome {
    bool ok = false;             // the program did everything it could
    bool submitted = false;      // the spooler accepted the job
    bool physicalConfirmed = false; // never set by the program; only a person can
    Backend backend = Backend::WindowsDriver;
    QString errorCode;           // stable, for tests and the log
    QString errorText;           // a sentence for the person at the counter
};

} // namespace dawak::printing
