#include "BenchModels.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	const TCHAR* const Names[] = {
		TEXT("Brannoc"), TEXT("Ysolde"), TEXT("Kettle"), TEXT("Morwen"), TEXT("Thessaly"),
		TEXT("Garrow"), TEXT("Pell"), TEXT("Auden"), TEXT("Ivra"), TEXT("Corvin"),
	};
	const TCHAR* const Roles[] = { TEXT("tank"), TEXT("healer"), TEXT("damage"), TEXT("damage"), TEXT("damage") };
	const TCHAR* const Kinds[] = { TEXT("rage"), TEXT("mana"), TEXT("energy"), TEXT("mana"), TEXT("mana") };
}

void UBenchPartyModel::Populate(const int32 Count)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchPartyModel::Populate);

	Members.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FBenchPartyMember& Member = Members[Index];
		const int32 Slot = Index % 10;
		Member.Name = Names[Slot];
		Member.Role = Roles[Index % 5];
		Member.ResourceKind = Kinds[Index % 5];
		Member.State = Slot == 3 ? TEXT("dead") : Slot == 7 ? TEXT("offline") : TEXT("alive");
		Member.bInRange = Slot != 5 && Slot != 8;
		Member.bTarget = Index == 2;
	}
	Advance(0.0);
}

void UBenchPartyModel::Advance(const double Seconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BenchPartyModel::Advance);

	for (int32 Index = 0; Index < Members.Num(); ++Index)
	{
		FBenchPartyMember& Member = Members[Index];
		if (Member.State != TEXT("alive"))
		{
			Member.Health = 0.0f;
			Member.Incoming = 0.0f;
			Member.Resource = 0.0f;
			Member.HealthText.Reset();
			continue;
		}

		const double Phase = Index * 0.7;
		Member.Health = float(FMath::Clamp(0.55 + 0.45 * FMath::Sin(Seconds * 1.3 + Phase), 0.02, 1.0));
		Member.Incoming = float(0.15 * (0.5 + 0.5 * FMath::Sin(Seconds * 0.7 + Phase)));
		Member.Resource = float(0.5 + 0.5 * FMath::Sin(Seconds * 0.9 + Phase * 1.3));
		Member.HealthText = FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Member.Health * 100.0f));
	}
}
