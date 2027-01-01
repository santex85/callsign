#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "ProbeGameMode.generated.h"

// Пустая карта, весь бой ставит AProbeBattle.
UCLASS()
class AProbeGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AProbeGameMode();
	virtual void StartPlay() override;
};
