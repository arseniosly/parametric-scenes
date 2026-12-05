// Editor module of ParametricScenes: binds the Bake / Unbake buttons of APSSceneActor (Details panel, CallInEditor) to PSBake and registers the console
// commands `ps.Bake` / `ps.Unbake` (selected scene actor, else the only one of the editor world). The commandlet and the tests live in this module too.
#include "Modules/ModuleManager.h"

#include "Adapter/PSSceneActor.h"
#include "Bake/PSBake.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSEditor, Log, All);

namespace
{
	// Runs Bake (bBake) or Unbake on the picked scene actor and logs the result. Used by the console commands and the Details buttons.
	void RunCommand(APSSceneActor* Scene, bool bBake)
	{
		FString Err;
		if (!Scene) Scene = PSBake::PickSceneActor(GEditor ? GEditor->GetEditorWorldContext().World() : nullptr, Err);
		if (!Scene) { UE_LOG(LogPSEditor, Error, TEXT("%s: %s"), bBake ? TEXT("ps.Bake") : TEXT("ps.Unbake"), *Err); return; }
		const PSBake::FResult R = bBake ? PSBake::Bake(Scene) : PSBake::Unbake(Scene);
		if (!R.bOk) UE_LOG(LogPSEditor, Error, TEXT("%s failed: %s"), bBake ? TEXT("Bake") : TEXT("Unbake"), *R.Error);
	}
}

/** Module class: hooks + console commands. Nothing to tune manually. */
class FPSEditorModule : public IModuleInterface
{
public:
	// Binds the hooks of APSSceneActor and registers ps.Bake / ps.Unbake.
	virtual void StartupModule() override
	{
		APSSceneActor::BakeHook().BindStatic([](APSSceneActor* A) { RunCommand(A, true); });
		APSSceneActor::UnbakeHook().BindStatic([](APSSceneActor* A) { RunCommand(A, false); });
		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(TEXT("ps.Bake"),
			TEXT("Bake the selected (or the only) PS Scene Actor into StaticMeshActors: ParametricScene/<Group>/<Group>_<NNNN>, FX in ParametricScene/FX. Undoable."),
			FConsoleCommandDelegate::CreateStatic([]() { RunCommand(nullptr, true); }), ECVF_Default));
		Commands.Add(IConsoleManager::Get().RegisterConsoleCommand(TEXT("ps.Unbake"),
			TEXT("Remove the baked actors of the selected (or the only) PS Scene Actor and show the scene actor again. Undoable."),
			FConsoleCommandDelegate::CreateStatic([]() { RunCommand(nullptr, false); }), ECVF_Default));
	}

	// Unbinds everything.
	virtual void ShutdownModule() override
	{
		APSSceneActor::BakeHook().Unbind();
		APSSceneActor::UnbakeHook().Unbind();
		for (IConsoleObject* C : Commands) IConsoleManager::Get().UnregisterConsoleObject(C);
		Commands.Empty();
	}

private:
	TArray<IConsoleObject*> Commands;
};

IMPLEMENT_MODULE(FPSEditorModule, ParametricScenesEditor)
