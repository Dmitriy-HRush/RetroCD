#ifndef RCD_UNIT_DISPLAY_LETTER_H
#define RCD_UNIT_DISPLAY_LETTER_H
#include "RCD_UNIT_ABI.H"

static DWORD RcdUnitDisplayLetter(const RCD_UNIT_INFO *unit)
{
    if (unit == NULL)
        return RCD_LETTER_AUTO;
    if (unit->ActualLetter < 26)
        return unit->ActualLetter;
    if (unit->DesiredLetter < 26)
        return unit->DesiredLetter;
    return RCD_LETTER_AUTO;
}

#endif
