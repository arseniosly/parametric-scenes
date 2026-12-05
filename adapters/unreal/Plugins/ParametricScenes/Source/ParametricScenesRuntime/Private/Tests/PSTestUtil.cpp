// Helpers shared by the ParametricScenes.Parity.* tests (see PSTestUtil.h).
#include "Tests/PSTestUtil.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Core/PSEmitter.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "HAL/PlatformMisc.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace PSTest
{
	namespace
	{
		// Resolves junctions/symlinks of a directory to its real path (Windows). Returns the input on failure.
		FString ResolveRealDir(const FString& Dir)
		{
#if PLATFORM_WINDOWS
			FString Native = Dir;
			FPaths::MakePlatformFilename(Native);
			HANDLE H = ::CreateFileW(*Native, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (H == INVALID_HANDLE_VALUE) return Dir;
			TCHAR Buf[2048];
			const DWORD Len = ::GetFinalPathNameByHandleW(H, Buf, UE_ARRAY_COUNT(Buf), VOLUME_NAME_DOS);
			::CloseHandle(H);
			if (Len == 0 || Len >= UE_ARRAY_COUNT(Buf)) return Dir;
			FString Real(Buf);
			if (Real.StartsWith(TEXT("\\?\\"))) Real.RightChopInline(4);
			FPaths::NormalizeFilename(Real);
			return Real;
#else
			return Dir;
#endif
		}
	}

	// Env override first, then the repo test folder next to the real plugin folder. Manually changeable: the relative path.
	FString FindExpectedJsonPath()
	{
		const FString Env = FPlatformMisc::GetEnvironmentVariable(TEXT("PS_EXPECTED_JSON"));
		if (!Env.IsEmpty()) return Env;
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ParametricScenes"));
		if (!Plugin.IsValid()) return FString();
		const FString Real = ResolveRealDir(Plugin->GetBaseDir());
		FString Path = FPaths::Combine(Real, TEXT("../../test/expected.json"));
		FPaths::CollapseRelativeDirectories(Path);
		return Path;
	}

	// Reads and parses expected.json.
	TSharedPtr<FJsonObject> LoadExpectedJson()
	{
		const FString Path = FindExpectedJsonPath();
		FString Text;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path))
		{
			UE_LOG(LogParametricScenes, Error, TEXT("expected.json not found (looked at '%s'); set PS_EXPECTED_JSON"), *Path);
			return nullptr;
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogParametricScenes, Error, TEXT("expected.json is not valid JSON: %s"), *Path);
			return nullptr;
		}
		return Root;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
