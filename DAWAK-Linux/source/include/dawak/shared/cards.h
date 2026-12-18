// The cards the terminal takes.
//
// One list, one place. A shop whose terminal takes a different card says so and
// this is the line that changes: the till's choice, the record on the sale and
// the words on both documents all read it from here, so no surface can drift
// from the others.
#pragma once

#include <QString>
#include <QVector>

namespace dawak::shared {

struct CardType
{
    const char *id; // stored on the sale
    const char *ar; // printed on an Arabic document
    const char *en; // printed on an English one
};

inline const QVector<CardType> &cardTypes()
{
    static const QVector<CardType> types = {
        {"visa", "فيزا", "Visa"},
        {"mastercard", "ماستركارد", "Mastercard"},
        {"meeza", "ميزة", "Meeza"},
        {"other", "أخرى", "Other"},
    };
    return types;
}

// Empty is a real answer: a sale from before the card type was recorded, or one
// whose card was not named, prints no type at all rather than empty brackets.
inline bool isCardType(const QString &id)
{
    for (const CardType &type : cardTypes()) {
        if (id == QLatin1String(type.id))
            return true;
    }
    return false;
}

inline QString cardTypeLabel(const QString &id, bool english)
{
    for (const CardType &type : cardTypes()) {
        if (id == QLatin1String(type.id))
            return QString::fromUtf8(english ? type.en : type.ar);
    }
    return QString();
}

} // namespace dawak::shared
