// How a shelf count splits into packs and loose pieces, read at the cases that
// put a wrong figure on the stock list.
//
// The stock list showed "Pack 17, Piece 0" for a medicine with no pack factor,
// while the panel under the same list said "on the shelf: 17 pieces" and the
// stock take said "the program holds 17 pieces". These checks read the same
// functions the list reads, so the two cannot disagree again without this
// failing.

#include "dawak/shared/grid_units.h"
#include "harness.h"

using namespace dawak::shared;

namespace {

void check(bool condition, const char *what, int packFactor, int onHand, int packs, int pieces)
{
    char detail[160];
    std::snprintf(detail, sizeof detail, " [factor %d, on hand %d: got %d packs, %d pieces]",
                  packFactor, onHand, packs, pieces);
    dawaktest::check(condition, std::string(what) + detail);
}

} // namespace

int main()
{
    // --- no pack factor: the count is all pieces ---------------------------
    check(packUnits(0, 17) == 0, "no pack factor shows no packs", 0, 17, packUnits(0, 17),
          pieceUnits(0, 17));
    check(pieceUnits(0, 17) == 17, "no pack factor shows the whole count as pieces", 0, 17,
          packUnits(0, 17), pieceUnits(0, 17));
    check(packUnits(1, 17) == 0, "a pack factor of one shows no packs either", 1, 17,
          packUnits(1, 17), pieceUnits(1, 17));
    check(pieceUnits(1, 17) == 17, "a pack factor of one is still pieces", 1, 17,
          packUnits(1, 17), pieceUnits(1, 17));

    // --- a real pack factor: whole packs, then the remainder --------------
    check(packUnits(10, 17) == 1 && pieceUnits(10, 17) == 7,
          "17 units of ten to a box is one pack and seven pieces", 10, 17, packUnits(10, 17),
          pieceUnits(10, 17));
    check(packUnits(10, 10) == 1 && pieceUnits(10, 10) == 0,
          "a full box leaves no loose pieces", 10, 10, packUnits(10, 10), pieceUnits(10, 10));
    check(packUnits(10, 7) == 0 && pieceUnits(10, 7) == 7,
          "less than a box is all pieces", 10, 7, packUnits(10, 7), pieceUnits(10, 7));
    check(packUnits(10, 300) == 30 && pieceUnits(10, 300) == 0,
          "thirty boxes is thirty packs", 10, 300, packUnits(10, 300), pieceUnits(10, 300));

    // --- an empty shelf ---------------------------------------------------
    check(packUnits(10, 0) == 0 && pieceUnits(10, 0) == 0,
          "an empty shelf is no packs and no pieces", 10, 0, packUnits(10, 0),
          pieceUnits(10, 0));
    check(packUnits(0, 0) == 0 && pieceUnits(0, 0) == 0,
          "an empty shelf with no pack factor is still zero and zero", 0, 0, packUnits(0, 0),
          pieceUnits(0, 0));

    // --- the two cells always add up to what the shelf line says ----------
    // The list's two cells and the panel's one figure have to be the same
    // quantity, or the screen contradicts itself again.
    const int factors[] = {0, 1, 2, 6, 10, 20, 100};
    const int counts[] = {0, 1, 5, 17, 29, 100, 1000};
    bool totalHolds = true;
    bool noNegative = true;
    for (int factor : factors) {
        for (int onHand : counts) {
            const int packs = packUnits(factor, onHand);
            const int pieces = pieceUnits(factor, onHand);
            const int sum = splitsIntoPacks(factor) ? packs * factor + pieces : packs + pieces;
            if (sum != onHand)
                totalHolds = false;
            if (packs < 0 || pieces < 0)
                noNegative = false;
        }
    }
    check(totalHolds, "packs and pieces always add up to the shelf count", 0, 0, 0, 0);
    check(noNegative, "neither cell is ever negative", 0, 0, 0, 0);

    return dawaktest::result("grid.units");
}
