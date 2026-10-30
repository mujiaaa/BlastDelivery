#pragma once

#include "CoreMinimal.h"

class SWidget;
class UBDAlphaSession;

namespace BDResults3D
{
    // A transparent, genuinely lit mesh scene rendered above the results panel.
    // Its bounded presentation simulation runs on Slate time while gameplay is paused.
    TSharedRef<SWidget> BombRain(UBDAlphaSession* Session);
}
