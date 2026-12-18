// The card list: four cards, one label per language, and an empty answer for a
// sale that names no card. The documents print the label this returns, so a
// card that has a name and no label, or a label in one language only, would
// print an empty pair of brackets on a customer's receipt.
#include "dawak/shared/cards.h"

#include <QCoreApplication>
#include <QString>

#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    auto check = [&failures](bool ok, const char *what) {
        if (!ok) {
            std::printf("FAIL %s\n", what);
            ++failures;
        }
    };

    const auto &types = dawak::shared::cardTypes();
    check(types.size() == 4, "four cards");
    for (const auto &type : types) {
        check(qstrlen(type.id) > 0, "every card has an id");
        check(qstrlen(type.ar) > 0, "every card has an Arabic label");
        check(qstrlen(type.en) > 0, "every card has an English label");
        check(dawak::shared::isCardType(QString::fromUtf8(type.id)), "the id is accepted");
        check(!dawak::shared::cardTypeLabel(QString::fromUtf8(type.id), false).isEmpty(),
              "the Arabic label is found");
        check(!dawak::shared::cardTypeLabel(QString::fromUtf8(type.id), true).isEmpty(),
              "the English label is found");
        check(dawak::shared::cardTypeLabel(QString::fromUtf8(type.id), false)
                  != dawak::shared::cardTypeLabel(QString::fromUtf8(type.id), true),
              "the two languages say something different");
    }
    check(dawak::shared::cardTypeLabel(QStringLiteral("visa"), false) == QString::fromUtf8("فيزا"),
          "visa reads فيزا in Arabic");
    check(dawak::shared::cardTypeLabel(QStringLiteral("visa"), true) == QStringLiteral("Visa"),
          "visa reads Visa in English");

    // Empty is a real answer, and so is nonsense: neither prints a label, and
    // neither is a card the service accepts.
    check(dawak::shared::cardTypeLabel(QString(), false).isEmpty(), "no type prints nothing");
    check(!dawak::shared::isCardType(QString()), "an empty type is not a card");
    check(dawak::shared::cardTypeLabel(QStringLiteral("amex"), true).isEmpty(),
          "an unknown card prints nothing");
    check(!dawak::shared::isCardType(QStringLiteral("amex")), "an unknown card is refused");

    if (failures == 0)
        std::printf("cards: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
