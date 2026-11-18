#include "dvrp_guard.hpp"
// DVRP adaptation: cooperative polling in every loop condition; scoped allocations.
/* SAS modified this file. */
/* (C) Copyright 2003 Jens Lysgaard. All rights reserved. */
/* OSI Certified Open Source Software */
/* This software is licensed under the Common Public License Version 1.0 */

#include <stdio.h>
#include <stdlib.h>
#include "basegrph.h"
#include "strngcmp.h"

// Legacy scratch pointers are overwritten at each entry; no cross-call graph ownership.
// Thread-local here as well as in the allocation scope (production remains serial).
thread_local int ConnectCallNr;
thread_local int StackSize, ComponentSize;
thread_local int ComponentNr;
thread_local char *OnStack;
thread_local int *NUMBER, *LOWLINK, *Stack, *Component;
thread_local ReachPtr AdjPtr, ResCompPtr;

void StrongConnect(int v)
{
  int a,w;

  ConnectCallNr++;

  LOWLINK[v]=ConnectCallNr;
  NUMBER[v]=ConnectCallNr;

  Stack[++StackSize]=v;
  OnStack[v]=1;

  for (a=1; (DVRP_CVRPSEP_Poll(), (a<=AdjPtr->LP[v].CFN)) ; a++)
  {
    w=AdjPtr->LP[v].FAL[a];
    if (NUMBER[w]==0)
    {
      StrongConnect(w);
      if (LOWLINK[w] < LOWLINK[v]) LOWLINK[v] = LOWLINK[w];
    }
    else
    if (NUMBER[w] < NUMBER[v])
    {
      if (OnStack[w])
      {
        if (NUMBER[w] < LOWLINK[v]) LOWLINK[v] = NUMBER[w];
      }
    }
  }


  if (LOWLINK[v]==NUMBER[v])
  {
    ComponentNr++;
    ComponentSize=0;

    while ( (DVRP_CVRPSEP_Poll(), ((StackSize > 0) && (NUMBER[Stack[StackSize]] >= NUMBER[v]))) )
    {
      OnStack[Stack[StackSize]]=0;
      Component[++ComponentSize]=Stack[StackSize--];
    }

    ReachSetForwList(ResCompPtr,Component,ComponentNr,ComponentSize);
  }

}


void ComputeStrongComponents(ReachPtr RPtr, ReachPtr ResultPtr,
                             int *NoOfComponents, int n,
                             char *CVWrk1,
                             int *IVWrk1, int *IVWrk2, int *IVWrk3,
                             int *IVWrk4)
{
  int i;

  OnStack = CVWrk1;

  NUMBER  = IVWrk1;
  LOWLINK = IVWrk2;
  Stack   = IVWrk3;
  Component = IVWrk4;

  for (i=1; (DVRP_CVRPSEP_Poll(), (i<=n)) ; i++)
  {
    NUMBER[i]=0;
    OnStack[i]=0;
  }

  ConnectCallNr = 0;
  StackSize = 0;
  ComponentNr = 0;

  AdjPtr = RPtr;
  ResCompPtr = ResultPtr;

  for (i=1; (DVRP_CVRPSEP_Poll(), (i<=n)) ; i++)
  {
    if (NUMBER[i]==0)
    StrongConnect(i);
  }

  *NoOfComponents = ComponentNr;
}
