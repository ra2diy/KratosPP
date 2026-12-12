#pragma once

#include <functional>
#include <set>
#include <vector>

#include <GeneralDefinitions.h>
#include <Common/EventSystems/EventSystem.h>

#include <Ext/Common/ScenarioInitScope.h>

class BuildingClass;
class BuildingTypeClass;
class CellClass;
class FootClass;
class TechnoClass;

// 引擎一格最多 3 个步兵，对应子格 2/3/4（East/South/Southeast）
static constexpr CoordStruct INF_SUBCELLS[3] =
{
	{  64, -64, 0 }, // East
	{ -64,  64, 0 }, // South
	{  64,  64, 0 }, // Southeast
};

enum class FoundationTerrainMode
{
	Default,
	Amphibious,
	Navy,
	Everywhere
};

struct FoundationPreview
{
	bool Valid = false;
	std::vector<CellStruct> Cells{};
	std::set<CellClass*> BlockedCells{};
	std::set<CellClass*> TerrainOrOverlayCells{};
	std::set<CellClass*> BuildingCells{};
	std::set<BuildingClass*> Buildings{};
	std::set<FootClass*> Foots{};
	bool HasOverlay = false;
};

struct PendingBuildingPlacement
{
	BuildingClass* Building = nullptr;
	TechnoClass* CallbackOwner = nullptr;
	int WaitedFrames = 0;
	int MaxWaitFrames = 15; // 最多等待 15 帧

	// 地基是否已经空出来（没有 Foot / 新建筑）
	std::function<bool()> IsReady;

	// 真正执行 ClearFoundation + ForcePlace
	std::function<bool()> Place;

	std::function<void(BuildingClass*)> OnPlaced;
	std::function<void(BuildingClass*)> OnFailed;
};

class PlacementManager
{
public:
	// ReleaseGifts 在继承/AE 完成后补上“放置后”回调
	static bool SetCallbacks(BuildingClass* pBuilding, std::function<void(BuildingClass*)> onPlaced,
		std::function<void(BuildingClass*)> onFailed = nullptr, TechnoClass* callbackOwner = nullptr);

	// 放置工具
	static CellStruct GetBuildingAnchor(const BuildingTypeClass* pType, CellStruct center) noexcept;
	static CellStruct GetBuildingAnchor(const BuildingClass* pBuilding, CellStruct center) noexcept;
	static CellStruct GetHostBuildingAnchor(const BuildingClass* pBuilding);

	static void FinalizeVirtualBuilding(BuildingClass* pBuilding);

	// 预览：不做任何修改，只按 GiftBox ClearFoundation 的同一套收集逻辑
	// 返回该 Foundation 上会被清理的格子/建筑/单位/Overlay。
	static bool PreviewFoundation(const BuildingTypeClass* pType,
		const CoordStruct& location, BuildingClass* pExclude,
		FoundationPreview& out,
		FoundationTerrainMode mode = FoundationTerrainMode::Default);

	// 放置建筑，含延迟放置，返回是否成功放置
	static bool PutBuilding(BuildingClass* pBuilding, const CoordStruct& location, CellClass* pCell,
		bool forceCreate, bool noBuildup, bool boomBuilding, BuildingClass* pExclude, bool& deferred,
		const CellStruct* pAnchor = nullptr, int waitFrames = 0);
	// 放置单位，返回是否成功放置，虚拟建筑也走这条逻辑（虚拟单位不占用格子）
	static bool PutMobile(TechnoClass* pTechno, CellClass* pCell,
		bool virtualUnit, bool forceCreate, CoordStruct& outCoords);
	// 获取一个可用的步兵子格坐标。
	// preferredSlot: 0=East, 1=South, 2=Southeast, -1=按顺序自动找。
	// 返回 false 时 outCoords 为格中心，表示三个子格都不可用。
	static bool GetInfantryPlacementCoords(CellClass* pCell, CoordStruct& outCoords, int preferredSlot = -1);

	// Events::LogicUpdateEvent，late 阶段（EventArgsLate）执行
	static void Update(EventSystem* sender, Event e, void* args);
	// Events::ScenarioStartEvent / ScenarioClearClassesEvent
	static void Clear(EventSystem* sender, Event e, void* args);
	static void OnObjectUnInit(EventSystem* sender, Event e, void* args);

	// 存读档：存档前把队列全部强制放下；读档后清空运行时队列
	static void SaveQueue(EventSystem* sender, Event e, void* args);
	static void LoadQueue(EventSystem* sender, Event e, void* args);

private:
	// 收集当前格子上的所有建筑，返回 true 表示找到了至少一个建筑，false 表示没有找到。
	static bool CollectBuildingsOnFoundation(CellClass* pCell, std::set<BuildingClass*>& buildings, BuildingClass* pExclude);
	// 收集当前格子上的所有单位，返回 true 表示找到了至少一个单位，false 表示没有找到。
	static bool CollectFootsOnFoundation(CellClass* pCell, std::set<FootClass*>& foots);
	// 收集整片 Foundation 上的单位
	static bool CollectFootsOnFoundation(BuildingClass* pBuilding, const CoordStruct& location, std::set<FootClass*>& foots);

	// 清除当前格子上的所有覆盖物、建筑、单位，但不放置新建筑。
	static bool ClearFoundation(BuildingClass* pBuilding, const CoordStruct& location, BuildingClass* pExclude, bool boomBuilding);

	// 强制放置建筑，不检查地基是否清理完毕。
	static bool ForcePlace(BuildingClass* pBuilding, const CoordStruct& location, DirType facing, bool noBuildup);
	static bool IsFoundationClear(BuildingClass* pBuilding, const CoordStruct& location);

	// 批量把 Foundation 里的 foot 移向最近的外部格（仅 ClearFoundation 内部使用）。
	static size_t MoveFootsToOutside(
		BuildingClass* pBuilding,
		const std::set<CellClass*>& foundationCells,
		const std::set<FootClass*>& foots,
		std::vector<FootClass*>& unassigned);

	static bool QueueBuildingPlacement(BuildingClass* pBuilding, const CoordStruct& location, DirType facing, bool noBuildup, bool boomBuilding, int waitFrames = 0);

	static void Tick();
	static void Flush();
	static void ClearAll(bool uninit);

	inline static std::vector<PendingBuildingPlacement> _pendingPlacements{};
};
