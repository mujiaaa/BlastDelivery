#pragma once

#include "CoreMinimal.h"

class SWidget;
class UBDAlphaSession;

namespace BDAlphaResults
{
    // Stars use Slate time; bomb rain composites an isolated 3D presentation scene.
    // Both animate while the completed gameplay world remains paused.
    TSharedRef<SWidget> Stars(UBDAlphaSession* Session);
    TSharedRef<SWidget> BombRain(UBDAlphaSession* Session);
}
