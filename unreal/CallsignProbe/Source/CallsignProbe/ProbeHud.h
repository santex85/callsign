#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "ProbeHud.generated.h"

class UFont;

// Надписи поверх боя при просмотре (-Watch): показатели слева сверху, клавиши слева снизу.
UCLASS()
class AProbeHud : public AHUD
{
	GENERATED_BODY()

public:
	AProbeHud();
	virtual void DrawHUD() override;

private:
	void DrawLines(const TArray<FString>& Lines, double Top, double Scale);

	UPROPERTY() TObjectPtr<UFont> Font;
};
