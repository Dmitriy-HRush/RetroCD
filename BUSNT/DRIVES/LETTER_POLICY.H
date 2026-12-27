/* Pure first-stage guard for the empty boot-pool probe only.
 * 'links' counts all visible drive letters resolved to this probe.
 * 'present' also covers a DOS mapping with no GetLogicalDrives bit. */
#ifndef RCD09_LETTER_POLICY_H
#define RCD09_LETTER_POLICY_H
static int Rcd09LetterAllowed(int show,int mapped,int bit,int exact,int single,
                             int addressMatch,unsigned int links)
{
    if(show)return !mapped && !bit && !links;
    return mapped && bit && exact && single && addressMatch && links==1;
}
#endif
