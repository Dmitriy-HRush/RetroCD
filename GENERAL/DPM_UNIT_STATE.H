#ifndef RCD_DPM_UNIT_STATE_H
#define RCD_DPM_UNIT_STATE_H

/* Common Win95/98 DPM lifetime and admission state. Include immediately
 * after RCD_UNIT_STATE, so there is no additional driver structure/ABI.
 * The mount caller must first retire the old medium via RcdFreeDiscMap.
 * MDS points inside the owned disc map; MDX owns a separate profile. */
static VOID
RcdDpmAttachUnit(PRCD_UNIT_STATE unit, PRCD_DPM_PROFILE profile,
                 PRCD_DPM_PROFILE ownedProfile)
{
    unit->DpmProfile = profile;
    unit->DpmOwnedProfile = ownedProfile;
    unit->DpmPhaseOriginMs = 0;
    unit->DpmPhaseOriginAngle256 = 0;
    unit->DpmPositionValid = FALSE;
    unit->DpmReadLastEndLba = 0;
    unit->DpmReadLinearStreak = 0;
    unit->DpmReadSeen = FALSE;
    unit->ReadSpeedKbps = 0;
    unit->DpmEnabled = (profile != NULL);
}

/* This function does not dereference a borrowed MDS map profile: map
 * teardown may already have released it by the time we are called. */
static VOID
RcdDpmDetachUnit(PRCD_UNIT_STATE unit)
{
    if (unit->DpmOwnedProfile != NULL)
        ExFreePool(unit->DpmOwnedProfile);
    RcdDpmAttachUnit(unit, NULL, NULL);
}

#endif /* RCD_DPM_UNIT_STATE_H */
