// How a shelf count splits into packs and loose pieces, in one place.
//
// The stock list showed "Pack 17, Piece 0" for a medicine with no pack factor
// while the panel under it, for the same medicine, said "on the shelf: 17
// pieces" and the stock take said "the program holds 17 pieces". Two units for
// one number on one screen: a pharmacist reading the list would think they had
// seventeen boxes where they had seventeen strips.
//
// The rule is the one the rest of the program already counts in: the shelf
// holds sellable units. A medicine with a pack factor splits those units into
// whole packs and the loose pieces left over. A medicine with no pack factor
// has no packs to show - its count is all pieces, the same unit the shelf line,
// the lot line and the stock-take line count in.
//
// Nothing here touches the database, the window or the locale: these are
// functions of two numbers, which is why the test can read them directly.

#ifndef DAWAK_SHARED_GRID_UNITS_H
#define DAWAK_SHARED_GRID_UNITS_H

namespace dawak::shared {

// Whether the count can be split into packs at all. A factor of one or none
// means nobody has told the program how many units a box holds.
inline bool splitsIntoPacks(int packFactor)
{
    return packFactor > 1;
}

// The whole packs in a shelf count. Zero when the pack factor is unknown: there
// are no packs to count, and a figure here would be read as boxes.
inline int packUnits(int packFactor, int onHand)
{
    if (!splitsIntoPacks(packFactor) || onHand <= 0)
        return 0;
    return onHand / packFactor;
}

// The loose pieces: the remainder over the packs, or the whole count when the
// pack factor is unknown.
inline int pieceUnits(int packFactor, int onHand)
{
    if (onHand <= 0)
        return 0;
    if (!splitsIntoPacks(packFactor))
        return onHand;
    return onHand % packFactor;
}

} // namespace dawak::shared

#endif // DAWAK_SHARED_GRID_UNITS_H
