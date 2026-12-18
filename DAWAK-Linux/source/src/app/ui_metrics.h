// One set of measurements for the whole program.
//
// Every panel used to carry its own numbers: a 12 here, a 18 there, a row 34
// high on one screen and 44 on the next. They were each reasonable and together
// they made a window that never lined up. These are the numbers; a screen that
// needs a gap uses one of them rather than inventing a fifth.
#ifndef DAWAK_UI_METRICS_H
#define DAWAK_UI_METRICS_H

namespace dawak
{
namespace metrics
{
// The spacing unit. Every gap in the program is a multiple of it.
constexpr int Unit = 8;
constexpr int Space = 8;
constexpr int SpaceWide = 16;
constexpr int PanelPadding = 16;

// Controls and rows.
constexpr int ControlHeight = 30;
constexpr int RowHeight = 34;
constexpr int GridHeaderHeight = 34;
constexpr int GroupTitleHeight = 16;
// The label column of a form row. Every panel that pairs a label with a field
// or a figure puts the label in this column, so the labels line up down the
// page instead of each row starting where its own text happens to end.
constexpr int FormLabelWidth = 140;

// The ribbon.
constexpr int RibbonTabHeight = 26;
constexpr int RibbonCommandHeight = 44;
constexpr int RibbonCommandWidth = 84;
constexpr int RibbonIcon = 18;

// Type sizes, in pixels, in one place so a screen cannot drift from the others.
// The design's own sizes, measured off the reference at 1024: a page title at
// 17, a card title at 15 to 16, table and body text at 12 to 13, captions at 11,
// and the big figures at 21 to 22. Poppins sets a little wider than the face
// this program used before, so body text at 13 takes the width 14 used to.
constexpr int BrandPx = 22;
constexpr int HeadingPx = 17;
constexpr int BodyPx = 13;
constexpr int SmallPx = 12;
constexpr int GroupTitlePx = 11;
} // namespace metrics
} // namespace dawak

#endif
