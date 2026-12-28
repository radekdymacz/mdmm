/**********************************************************************

  resamplesubs.c

  Real-time library interface by Dominic Mazzoni

  Based on resample-1.7:
    http://www-ccrma.stanford.edu/~jos/resample/

  Dual-licensed as LGPL and BSD; see README.md and LICENSE* files.

  This file provides the routines that do sample-rate conversion
  on small arrays, calling routines from filterkit.

**********************************************************************/

/* Definitions */
#include "resample_defs.h"

#include "filterkit.h"

#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

/* Sampling rate up-conversion only subroutine;
 * Slightly faster than down-conversion;
 */
int lrsSrcUp(float X[],
             float Y[],
             double factor,
             double *TimePtr,
             UWORD Nx,
             UWORD Nwing,
             float LpScl,
             float Imp[],
             float ImpD[],
             BOOL Interp)
{
    float *Xp, *Ystart;
    float v;
    
    double CurrentTime = *TimePtr;
    double dt;                 /* Step through input signal */ 
    double endTime;            /* When Time reaches EndTime, return to user */
    
    dt = 1.0/factor;           /* Output sampling period */
    
    Ystart = Y;
    endTime = CurrentTime + Nx;
    while (CurrentTime < endTime)
    {
        double LeftPhase = CurrentTime-floor(CurrentTime);
        double RightPhase = 1.0 - LeftPhase;

        Xp = &X[(int)CurrentTime]; /* Ptr to current input sample */
        /* Perform left-wing inner product */
        v = lrsFilterUp(Imp, ImpD, Nwing, Interp, Xp,
                        LeftPhase, -1);
        /* Perform right-wing inner product */
        v += lrsFilterUp(Imp, ImpD, Nwing, Interp, Xp+1, 
                         RightPhase, 1);

        v *= LpScl;   /* Normalize for unity filter gain */

        *Y++ = v;               /* Deposit output */
        CurrentTime += dt;      /* Move to next sample by time increment */
    }

    *TimePtr = CurrentTime;
    return (Y - Ystart);        /* Return the number of output samples */
}

/* Samples of the signals side by side, so that one coefficient is applied to all of them at once */
#define GroupWindow 256

/* One wing, in the order lrsFilterUp adds it up: the sums are the same to the bit */
static void filterUpGroup(float v[GroupSize], const float *Imp, UWORD Nwing,
                          float (*Xp)[GroupSize], double Ph, int Inc)
{
    const float *Hp, *End;
    int c;

    Ph *= Npc;
    Hp = &Imp[(int)Ph];
    End = &Imp[Nwing];
    if (Inc == 1)
    {
        End--;
        if (Ph == 0)
            Hp += Npc;
    }

    for (c = 0; c < GroupSize; c++)
        v[c] = 0.0f;

    while (Hp < End) {
        const float h = *Hp;
        for (c = 0; c < GroupSize; c++) {
            const float t = h * (*Xp)[c];
            v[c] += t;
        }
        Hp += Npc;
        Xp += Inc;
    }
}

int lrsSrcUpGroup(float *X[], float *Y[], int count, double factor, double *TimePtr,
                  UWORD Nx, UWORD Nwing, float LpScl, float Imp[])
{
    float window[GroupWindow][GroupSize];
    float left[GroupSize], right[GroupSize];
    const int reach = (int)(Nwing / Npc) + 1;     /* samples a wing can touch */
    int first = 0, filled = 0;                    /* the samples [first, first + filled) are in the window */
    int out = 0, c, i;
    double CurrentTime = *TimePtr;
    const double dt = 1.0/factor;
    const double endTime = CurrentTime + Nx;

    while (CurrentTime < endTime)
    {
        const double LeftPhase = CurrentTime-floor(CurrentTime);
        const double RightPhase = 1.0 - LeftPhase;
        const int at = (int)CurrentTime;

        if (at + 1 + reach >= first + filled)
        {
            /* The callers keep Xoff samples, more than a wing, on both sides of the range */
            const int last = (int)endTime + 1 + reach;
            first = at - reach;
            filled = MIN(GroupWindow, last - first + 1);
            for (i = 0; i < filled; i++)
                for (c = 0; c < GroupSize; c++)
                    window[i][c] = c < count ? X[c][first + i] : 0.0f;
        }

        filterUpGroup(left, Imp, Nwing, &window[at - first], LeftPhase, -1);
        filterUpGroup(right, Imp, Nwing, &window[at + 1 - first], RightPhase, 1);

        for (c = 0; c < count; c++) {
            float v = left[c];
            v += right[c];
            v *= LpScl;
            Y[c][out] = v;
        }
        out++;
        CurrentTime += dt;
    }

    *TimePtr = CurrentTime;
    return out;
}

/* Sampling rate conversion subroutine */

int lrsSrcUD(float X[],
             float Y[],
             double factor,
             double *TimePtr,
             UWORD Nx,
             UWORD Nwing,
             float LpScl,
             float Imp[],
             float ImpD[],
             BOOL Interp)
{
    float *Xp, *Ystart;
    float v;

    double CurrentTime = (*TimePtr);
    double dh;                 /* Step through filter impulse response */
    double dt;                 /* Step through input signal */
    double endTime;            /* When Time reaches EndTime, return to user */
    
    dt = 1.0/factor;            /* Output sampling period */
    
    dh = MIN(Npc, factor*Npc);  /* Filter sampling period */
    
    Ystart = Y;
    endTime = CurrentTime + Nx;
    while (CurrentTime < endTime)
    {
        double LeftPhase = CurrentTime-floor(CurrentTime);
        double RightPhase = 1.0 - LeftPhase;

        Xp = &X[(int)CurrentTime];     /* Ptr to current input sample */
        /* Perform left-wing inner product */
        v = lrsFilterUD(Imp, ImpD, Nwing, Interp, Xp,
                        LeftPhase, -1, dh);
        /* Perform right-wing inner product */
        v += lrsFilterUD(Imp, ImpD, Nwing, Interp, Xp+1, 
                         RightPhase, 1, dh);

        v *= LpScl;   /* Normalize for unity filter gain */
        *Y++ = v;               /* Deposit output */
        
        CurrentTime += dt;      /* Move to next sample by time increment */
    }

    *TimePtr = CurrentTime;
    return (Y - Ystart);        /* Return the number of output samples */
}
