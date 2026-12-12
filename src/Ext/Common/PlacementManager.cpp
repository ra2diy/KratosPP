#include "PlacementManager.h"

#include <FootClass.h>
#include <BuildingClass.h>
#include <CellClass.h>
#include <MapClass.h>
#include <TechnoClass.h>
#include <Helpers/Enumerators.h>

#include <Ext/Helper/Gift.h>
#include <Ext/Helper/Scripts.h>
#include <Extension/TechnoExt.h>
#include <Ext/TechnoType/TechnoStatus.h>

#include <Utilities/Debug.h>
#include <Helpers/Macro.h>

#include <set>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <climits>
#include <utility>

// MCV路径，大于2x2的建筑锚点要向左上方偏移1格
CellStruct PlacementManager::GetBuildingAnchor(const BuildingTypeClass* pType, CellStruct center) noexcept
{
	if (pType && (pType->GetFoundationWidth() > 2 || pType->GetFoundationHeight(false) > 2))
	{
		--center.X;
		--center.Y;
	}
	return center;
}

CellStruct PlacementManager::GetBuildingAnchor(const BuildingClass* pBuilding, CellStruct center) noexcept
{
	if (!pBuilding || !pBuilding->Type)
	{
		return center;
	}
	return GetBuildingAnchor(pBuilding->Type, center);
}

// 从已有建筑实际占用的 foundation 格反推左上 anchor
CellStruct PlacementManager::GetHostBuildingAnchor(const BuildingClass* pBuilding)
{
	if (!pBuilding || !pBuilding->Type)
	{
		return CellStruct{ 0, 0 };
	}

	// 实测：6x4 建筑 raw Location 的格子是 anchor (0,0)，
	// 而 MCV 收起参考格是 (1,1)。所以 >2 时要从 Location 向 +1 取参考格，
	// 不能再套用 IDA 里看起来像 Location-1 的公式；那个 pos 与 YRpp
	// ObjectClass::Location 不是同一个字段。
	const CoordStruct coords = pBuilding->Location;
	CellStruct cell = CellClass::Coord2Cell(coords);

	if (pBuilding->Type->GetFoundationWidth() > 2 || pBuilding->Type->GetFoundationHeight(false) > 2)
	{
		++cell.X;
		++cell.Y;
	}

	return cell;
}

void PlacementManager::FinalizeVirtualBuilding(BuildingClass* pBuilding)
{
	// Begin_Mode(Idle) 在 Construction -> Idle 时只是把 Idle 写进 QueueBState，
	// 真正应用要等下一次 Update 的 CurSuperStage 块。那之前 ProcessAnims 仍以
	// Construction 跑，动画结束时还会重新初始化当前阶段（v81 分支），于是循环播放。
	// 先把 BState/QueueBState 复位成 None，让 Begin_Mode 立即应用 Idle。
	pBuilding->BState = BStateType::None;		// 0x534
	pBuilding->QueueBState = BStateType::None;	// 0x538

	pBuilding->BeginMode(BStateType::Idle);		// LastSuperStage == -1 -> 立即应用
	pBuilding->IsReadyToCommence = true;
	pBuilding->Place(false);
	pBuilding->QueueMission(Mission::Guard, false);
}

// 收集地基上的建筑
bool PlacementManager::CollectBuildingsOnFoundation(CellClass* pCell, std::set<BuildingClass*>& buildings, BuildingClass* pExclude)
{
	if (!pCell)
	{
		return false;
	}

	bool found = false;

	for (NextObject object(pCell->GetContent()); object; ++object)
	{
		BuildingClass* pTarget = abstract_cast<BuildingClass*, true>(*object);
		if (!pTarget || pTarget == pExclude)
		{
			continue;
		}

		TechnoClass* pTargetTechno = abstract_cast<TechnoClass*, true>(pTarget);
		if (IsDeadOrInvisible(pTargetTechno))
		{
			// 死建筑也要清掉，否则第 3 步会失败
			buildings.insert(pTarget);
			found = true;
			continue;
		}

		if (TechnoStatus* pStatus = GetStatus<TechnoExt, TechnoStatus>(pTargetTechno))
		{
			if (pStatus->VirtualUnit || pStatus->AmIStand())
			{
				// 虚单位不占格子，无需处理
				continue;
			}
		}

		buildings.insert(pTarget);
		found = true;
	}

	return found;
}

// 收集地基上的单位
bool PlacementManager::CollectFootsOnFoundation(CellClass* pCell, std::set<FootClass*>& foots)
{
	if (!pCell)
	{
		return false;
	}

	bool found = false;

	for (NextObject object(pCell->GetContent()); object; ++object)
	{
		if (FootClass* pTarget = abstract_cast<FootClass*, true>(*object))
		{
			foots.insert(pTarget);
			found = true;
		}
	}

	return found;
}

bool PlacementManager::CollectFootsOnFoundation(BuildingClass* pBuilding, const CoordStruct& location, std::set<FootClass*>& foots)
{
	if (!pBuilding || !pBuilding->Type || !pBuilding->Type->FoundationData)
	{
		return false;
	}

	bool found = false;
	for (const CellStruct* p = pBuilding->Type->FoundationData; p->X != 0x7FFF || p->Y != 0x7FFF; ++p)
	{
		const CellStruct cell
		{
			static_cast<short>(location.X / 256 + p->X),
			static_cast<short>(location.Y / 256 + p->Y)
		};

		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
		{
			found |= CollectFootsOnFoundation(pCell, foots);
		}
	}
	return found;
}

bool PlacementManager::PreviewFoundation(const BuildingTypeClass* pType,
	const CoordStruct& location, BuildingClass* pExclude, FoundationPreview& out,
	FoundationTerrainMode mode)
{
	out = {};
	if (!pType || !pType->FoundationData)
	{
		return false;
	}

	std::set<CellClass*> cells{};
	for (const CellStruct* p = pType->FoundationData;
		p->X != 0x7FFF || p->Y != 0x7FFF; ++p)
	{
		const CellStruct cell
		{
			static_cast<short>(location.X / 256 + p->X),
			static_cast<short>(location.Y / 256 + p->Y)
		};

		CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
		if (!pCell || !cells.insert(pCell).second)
		{
			continue;
		}

		out.Cells.push_back(pCell->MapCoords);
		bool terrainOrOverlay = false;
		switch (mode)
		{
		case FoundationTerrainMode::Default:
			terrainOrOverlay = pCell->OverlayTypeIndex != -1
				|| pCell->GetTerrain(false) != nullptr
				|| pCell->LandType == LandType::Rock
				|| pCell->LandType == LandType::Wall
				|| pCell->LandType == LandType::Water;
			break;
		case FoundationTerrainMode::Amphibious:
			terrainOrOverlay = pCell->OverlayTypeIndex != -1
				|| pCell->GetTerrain(false) != nullptr
				|| pCell->LandType == LandType::Rock
				|| pCell->LandType == LandType::Wall;
			break;
		case FoundationTerrainMode::Navy:
			terrainOrOverlay = pCell->LandType != LandType::Water
				|| pCell->OverlayTypeIndex != -1
				|| pCell->GetTerrain(false) != nullptr;
			break;
		case FoundationTerrainMode::Everywhere:
			terrainOrOverlay = false;
			break;
		}
		if (pCell->OverlayTypeIndex != -1)
		{
			out.HasOverlay = true;
		}
		if (terrainOrOverlay)
		{
			out.TerrainOrOverlayCells.insert(pCell);
		}

		const bool hasBuilding = CollectBuildingsOnFoundation(
			pCell, out.Buildings, pExclude);
		if (hasBuilding)
		{
			out.BuildingCells.insert(pCell);
		}
		// Movable units are expelled by ClearFoundation; they are not hard blockers.
		CollectFootsOnFoundation(pCell, out.Foots);

		if (terrainOrOverlay || hasBuilding)
		{
			out.BlockedCells.insert(pCell);
		}
	}

	out.Valid = !out.Cells.empty();
	return out.Valid;
}

// 清理地基：杀掉占格建筑，再清 Overlay。
// 返回 false 表示还有无法清除的建筑，调用方不要强行 Unlimbo。
bool PlacementManager::ClearFoundation(BuildingClass* pBuilding, const CoordStruct& location, BuildingClass* pExclude, bool boomBuilding)
{
	if (!pBuilding || !pBuilding->Type || !pBuilding->Type->FoundationData)
	{
		return false;
	}

	// 去重收集：同一栋 2x3 会在多个格子上出现
	std::set<CellClass*> cells;
	std::set<BuildingClass*> buildings;
	std::set<FootClass*> foots;

	for (const CellStruct* p = pBuilding->Type->FoundationData; p->X != 0x7FFF || p->Y != 0x7FFF; ++p)
	{
		const CellStruct cell
		{
			static_cast<short>(location.X / 256 + p->X),
			static_cast<short>(location.Y / 256 + p->Y)
		};

		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
		{
			cells.insert(pCell);
			// 收集建筑
			CollectBuildingsOnFoundation(pCell, buildings, pExclude);
			// 收集单位
			CollectFootsOnFoundation(pCell, foots);
		}
	}

	Debug::Log("[PlacementTrace] clear type=%s cells=%d buildings=%d foots=%d\n",
		pBuilding->Type->ID, static_cast<int>(cells.size()),
		static_cast<int>(buildings.size()), static_cast<int>(foots.size()));
	for (CellClass* pCell : cells)
	{
		Debug::Log("[PlacementTrace] clear-before cell=%d,%d flags=%X\n",
			pCell->MapCoords.X, pCell->MapCoords.Y, pCell->OccupationFlags);
	}

	// Non-destructive mode: a building on the foundation is a hard blocker.
	// Units are still expelled below; buildings are never damaged/removed.
	if (!boomBuilding && !buildings.empty())
	{
		Debug::Log("[PlacementTrace] clear-refused type=%s buildings=%d\n",
			pBuilding->Type->ID, static_cast<int>(buildings.size()));
		return false;
	}

	// 快速处理，如果是1x1直接用Scatter处理
	if (cells.size() == 1)
	{
		for (FootClass* pFoot : foots)
		{
			pFoot->Scatter(location, true, false);
		}
	}
	else
	{
		// 建筑级批量分配：outsideCells 只构建一次，所有 foot 统一按距离分配，
		// 不用 Scatter，也不瞬移；等待超时后再传送保底。
		std::vector<FootClass*> unassigned;

		MoveFootsToOutside(pBuilding, cells, foots, unassigned);

		if (!unassigned.empty())
		{
			Debug::Log("[PlacementManager] %zu foots have no outside cell for building %p\n", unassigned.size(), pBuilding);
		}
	}

	// 同步杀掉所有占格建筑（含友军）
	for (BuildingClass* pTarget : buildings)
	{
		if (boomBuilding)
		{
			if (pTarget->Health > 0 && pTarget->IsAlive)
			{
				pTarget->TakeDamage(pTarget->Health + 1, pTarget->Type->Crewed);
			}
		}
		if (!boomBuilding || !pTarget->InLimbo)
		{
			pTarget->Limbo();
		}
		pTarget->AfterDestruction();
		pTarget->UnInit();
	}

	// 最后清 Overlay/Rubble（UnInit/AfterDestruction 可能又写回来）
	for (CellClass* pCell : cells)
	{
		if (pCell->OverlayTypeIndex != -1)
		{
			pCell->OverlayTypeIndex = -1;
			pCell->unknown_11D = 0; // Powerup
			pCell->Rubble = nullptr; // field_40
		}
	}

	for (CellClass* pCell : cells)
	{
		Debug::Log("[PlacementTrace] clear-after cell=%d,%d flags=%X\n",
			pCell->MapCoords.X, pCell->MapCoords.Y, pCell->OccupationFlags);
	}
	return true;
}

// 强制放置建筑（无视地形、重叠等限制）
bool PlacementManager::ForcePlace(BuildingClass* pBuilding, const CoordStruct& location, DirType facing, bool noBuildup)
{
	if (!pBuilding || !pBuilding->Type || !pBuilding->Type->FoundationData)
	{
		return false;
	}

	// 放置建筑
	bool placed;
	{
		ScenarioInitScope scope;
		placed = pBuilding->Unlimbo(location, facing);
	}
	if (!placed || pBuilding->InLimbo)
	{
		return false;
	}
	Debug::Log("[PlacementTrace] force type=%s coords=%d,%d,%d map=%d,%d\n",
		pBuilding->Type->ID, pBuilding->Location.X, pBuilding->Location.Y,
		pBuilding->Location.Z, pBuilding->GetMapCoords().X, pBuilding->GetMapCoords().Y);
	if (pBuilding->Type->FoundationData)
	{
		for (const CellStruct* p = pBuilding->Type->FoundationData;
			p->X != 0x7FFF || p->Y != 0x7FFF; ++p)
		{
			const CellStruct cell{
				static_cast<short>(location.X / 256 + p->X),
				static_cast<short>(location.Y / 256 + p->Y) };
			if (CellClass* pCell = MapClass::Instance->TryGetCellAt(cell))
			{
				Debug::Log("[PlacementTrace] force-after cell=%d,%d flags=%X\n",
					cell.X, cell.Y, pCell->OccupationFlags);
			}
		}
	}

	if (!noBuildup)
	{
		if (TechnoStatus* pStatus = GetStatus<TechnoExt, TechnoStatus>(pBuilding))
		{
			pStatus->ForcePlaced = true;
		}
	}

	if (noBuildup)
	{
		// 立即完工，不播建造动画（宿主同一帧就会被删）
		FinalizeVirtualBuilding(pBuilding);
	}
	else
	{
		// 清工作动画，保留 Buildup；落成后补回 SuperAnim
		pBuilding->DestroyNthAnim(BuildingAnimSlot::All);
		pBuilding->BeginMode(BStateType::Construction);
		pBuilding->IsReadyToCommence = false;
		// 已经在 Construction 里就不要再重排，否则会多一次 Begin_Mode
		if (pBuilding->CurrentMission != Mission::Construction)
		{
			pBuilding->QueueMission(Mission::Construction, false);
			pBuilding->NextMission(); // 直接切，绕过 6DD 门控；同时把 MissionStatus 置 0
		}
	}
	return true;
}

bool PlacementManager::IsFoundationClear(BuildingClass* pBuilding, const CoordStruct& location)
{
	if (!pBuilding || !pBuilding->Type || !pBuilding->Type->FoundationData)
	{
		return false;
	}

	for (const CellStruct* p = pBuilding->Type->FoundationData; p->X != 0x7FFF || p->Y != 0x7FFF; ++p)
	{
		const CellStruct cell
		{
			static_cast<short>(location.X / 256 + p->X),
			static_cast<short>(location.Y / 256 + p->Y)
		};

		CellClass* pCell = MapClass::Instance->TryGetCellAt(cell);
		if (!pCell)
		{
			continue;
		}

		// 0x20 Units, 0x40 Aircrafts, 0x80 Buildings
		// 直接看占用位，避免遍历 CellClass::Content 时碰到已释放对象
		if (pCell->OccupationFlags & (0x20 | 0x40 | 0x80))
		{
			return false;
		}
	}

	// 占用位可能滞后一帧，再用当前 Foot 数组核对一次
	std::set<FootClass*> foots;
	CollectFootsOnFoundation(pBuilding, location, foots);
	if (!foots.empty())
	{
		return false;
	}

	return true;
}

bool PlacementManager::QueueBuildingPlacement(BuildingClass* pBuilding, const CoordStruct& location, DirType facing, bool noBuildup, bool boomBuilding, int waitFrames)
{
	int cellCount = 0;
	for (const CellStruct* p = pBuilding->Type->FoundationData; p->X != 0x7FFF || p->Y != 0x7FFF; ++p)
	{
		++cellCount;
	}

	PendingBuildingPlacement item;
	item.Building = pBuilding;
	item.MaxWaitFrames = waitFrames > 0 ? waitFrames : (120 + cellCount * 3);
	item.IsReady = [pBuilding, location]()
		{
			return IsFoundationClear(pBuilding, location);
		};
	item.Place = [pBuilding, location, facing, noBuildup, boomBuilding]()
		{
			// 等待期间可能又出现建筑/单位，放置前再清一次
			if (!ClearFoundation(pBuilding, location, nullptr, boomBuilding))
			{
				return false;
			}

			// 重新收集所有占据单位，先完整保存状态，再 Limbo
			std::set<FootClass*> foots;
			CollectFootsOnFoundation(pBuilding, location, foots);
			for (FootClass* pFoot : foots)
			{
				pFoot->SetDestination(nullptr, true);
				pFoot->Limbo();
			}

			const bool placed = ForcePlace(pBuilding, location, facing, noBuildup);

			// 建筑已落下，把刚才 Limbo 的单位放出来
			for (FootClass* pFoot : foots)
			{
				if (!pFoot || !pFoot->InLimbo || !pFoot->GetTechnoType())
				{
					continue;
				}
				CellStruct oldCell = pFoot->GetMapCoords();
				TechnoTypeClass* pType = pFoot->GetTechnoType();
				// 建筑已经 ForcePlace，Foundation 已经被占住。
				// 直接让引擎找附近空位，不需要再自己判 Foundation。
				CellStruct nearCell = MapClass::Instance->NearByLocation(
					oldCell,
					pType->SpeedType,
					-1,
					pType->MovementZone,
					false,
					1, 1,
					true,
					false,
					false,
					true,
					oldCell,
					false,
					false);

				if (CellClass* pNearbyCell = MapClass::Instance->TryGetCellAt(nearCell))
				{
					CoordStruct outCoords;
					if (!PutMobile(pFoot, pNearbyCell, false, false, outCoords))
					{
						pFoot->UnInit();
					}
				}
				else
				{
					pFoot->UnInit();
				}
			}

			return placed;
		};

	_pendingPlacements.emplace_back(std::move(item));
	return true;
}

bool PlacementManager::PutBuilding(BuildingClass* pBuilding, const CoordStruct& location, CellClass* pCell, bool forceCreate, bool noBuildup, bool boomBuilding, BuildingClass* pExclude, bool& deferred, const CellStruct* pAnchor, int waitFrames)
{
	deferred = false;

	const CellStruct anchor = pAnchor ? *pAnchor : GetBuildingAnchor(pBuilding, pCell->MapCoords);
	CoordStruct xyz = CellClass::Cell2Coord(anchor, location.Z);
	Debug::Log("[PlacementTrace] put type=%s click=%d,%d anchor=%d,%d xy=%d,%d,%d force=%d noBuildup=%d\n",
		pBuilding->Type->ID, pCell->MapCoords.X, pCell->MapCoords.Y,
		anchor.X, anchor.Y, xyz.X, xyz.Y, xyz.Z,
		forceCreate ? 1 : 0, noBuildup ? 1 : 0);

	if (forceCreate)
	{
		// 清理地基上的 Overlay、建筑；清不干净就不要强行叠放
		if (!ClearFoundation(pBuilding, xyz, pExclude, boomBuilding))
		{
			return false;
		}
		// 清完地基后不立即放下：先让单位离开，再延迟放置
		deferred = QueueBuildingPlacement(pBuilding, xyz, DirType::North, noBuildup, boomBuilding, waitFrames);
		Debug::Log("[PlacementTrace] put-deferred type=%s deferred=%d\n",
			pBuilding->Type->ID, deferred ? 1 : 0);
		return deferred;
	}

	// 常规放置建筑（地形、重叠、占用等限制）
	if (!pBuilding->Type->CanCreateHere(anchor, pBuilding->Owner))
	{
		return false;
	}

	// 原生 MCV/侧栏的排队时机：Put 之前先排 Construction
	pBuilding->QueueMission(Mission::Construction, false);
	if (!pBuilding->Unlimbo(xyz, DirType::North))
	{
		return false;
	}

	if (noBuildup)
	{
		// 立即完工，不播建造动画
		FinalizeVirtualBuilding(pBuilding);
	}
	else
	{
		// 关键：让 Construction 在第一次 BuildingClass::Update 之前成为 currentMission。
		// 只 QueueMission 不够——NextMission 被 IsReadyToCommence(6DD) 门控，
		// 6DD 要等 ProcessAnims 把动画放完才置 1；等到那时才切任务，
		// Mission_Construction 的 MissionStatus==0 分支会再 Begin_Mode(Construction)，
		// 把已经放完的动画从第 0 帧重播（“播两次”）。
		// 先关 6DD，防止 status==1 分支在第一次 Update 就 Place
		pBuilding->IsReadyToCommence = false;
		// 已经在 Construction 里就不要再重排，否则会多一次 Begin_Mode
		if (pBuilding->CurrentMission != Mission::Construction)
		{
			pBuilding->QueueMission(Mission::Construction, false);
			pBuilding->NextMission(); // 直接切，绕过 6DD 门控；同时把 MissionStatus 置 0
		}
	}
	return true;
}

bool PlacementManager::PutMobile(TechnoClass* pTechno, CellClass* pCell, bool virtualUnit, bool forceCreate, CoordStruct& outCoords)
{
	const DWORD occFlags = pCell->OccupationFlags;
	outCoords = pCell->GetCoordsWithBridge();

	if (pTechno->WhatAmI() == AbstractType::Infantry)
	{
		// 三个子格都不可用时退回格中心，由后续放置逻辑决定是否换格。
		GetInfantryPlacementCoords(pCell, outCoords);
	}

	const bool skipChecks = forceCreate || virtualUnit;
	bool placed;
	if (skipChecks)
	{
		ScenarioInitScope scope;
		placed = pTechno->Unlimbo(outCoords, DirType::East);
	}
	else
	{
		placed = pTechno->Unlimbo(outCoords, DirType::East);
	}

	if (virtualUnit)
	{
		// 虚拟单位不占用格子
		pCell->OccupationFlags = occFlags;
	}

	if (!placed)
	{
		pCell->OccupationFlags = occFlags;
		return false;
	}

	return true;
}

bool PlacementManager::GetInfantryPlacementCoords(CellClass* pCell, CoordStruct& outCoords, int preferredSlot)
{
	outCoords = CoordStruct::Empty;
	if (!pCell)
	{
		return false;
	}

	const CoordStruct center = pCell->GetCoordsWithBridge();
	outCoords = center;

	auto trySlot = [&](int slot) -> bool
	{
		if (slot < 0 || slot >= 3)
		{
			return false;
		}

		const CoordStruct& offset = INF_SUBCELLS[slot];
		CoordStruct wanted = center;
		wanted.X += offset.X;
		wanted.Y += offset.Y;

		CoordStruct sub{};
		pCell->FindInfantrySubposition(&sub, wanted, false, false, true);
		if (sub.X == -1 && sub.Y == -1)
		{
			return false;
		}

		outCoords = sub;
		return true;
	};

	if (preferredSlot >= 0 && preferredSlot < 3 && trySlot(preferredSlot))
	{
		return true;
	}

	for (int slot = 0; slot < 3; ++slot)
	{
		if (slot == preferredSlot)
		{
			continue;
		}
		if (trySlot(slot))
		{
			return true;
		}
	}

	return false;
}

size_t PlacementManager::MoveFootsToOutside(
	BuildingClass* pBuilding,
	const std::set<CellClass*>& foundationCells,
	const std::set<FootClass*>& foots,
	std::vector<FootClass*>& unassigned)
{
	unassigned.clear();

	if (!pBuilding || !pBuilding->Type || foots.empty())
	{
		unassigned.assign(foots.begin(), foots.end());
		return 0;
	}

	// 1. Foundation 格子，只用于排除
	std::unordered_set<int> foundationKeys;
	foundationKeys.reserve(foundationCells.size() * 2);

	auto CellKey = [](const CellStruct& cell) noexcept
	{
		return (static_cast<int>(cell.Y) << 16) |
			static_cast<unsigned short>(cell.X);
	};

	for (CellClass* pCell : foundationCells)
	{
		if (pCell)
		{
			foundationKeys.insert(CellKey(pCell->MapCoords));
		}
	}

	// 2. 外圈候选；不再检查通行性/建筑/占用，只排除 Foundation 自己
	std::unordered_map<int, CellClass*> candidateMap;
	candidateMap.reserve(foundationCells.size() * 4 + 16);

	auto AddCandidate = [&](const CellStruct& pos)
	{
		const int key = CellKey(pos);
		if (foundationKeys.contains(key) || candidateMap.contains(key))
		{
			return;
		}

		if (CellClass* pCell = MapClass::Instance->TryGetCellAt(pos))
		{
			candidateMap.emplace(key, pCell);
		}
	};

	// anchor：优先用 FoundationOutside 需要的左上角
	CellStruct anchor = pBuilding->GetMapCoords();
	if (!foundationCells.empty())
	{
		int minCellX = INT_MAX;
		int minCellY = INT_MAX;

		for (CellClass* pCell : foundationCells)
		{
			if (!pCell) continue;
			minCellX = std::min(minCellX, static_cast<int>(pCell->MapCoords.X));
			minCellY = std::min(minCellY, static_cast<int>(pCell->MapCoords.Y));
		}

		int minOffsetX = 0;
		int minOffsetY = 0;

		if (pBuilding->Type->FoundationData)
		{
			bool found = false;
			for (int i = 0; ; ++i)
			{
				const CellStruct offset = pBuilding->Type->FoundationData[i];
				if (offset.X == 0x7FFF && offset.Y == 0x7FFF)
				{
					break;
				}
				if (!found)
				{
					minOffsetX = offset.X;
					minOffsetY = offset.Y;
					found = true;
				}
				else
				{
					minOffsetX = std::min(minOffsetX, static_cast<int>(offset.X));
					minOffsetY = std::min(minOffsetY, static_cast<int>(offset.Y));
				}
			}
		}

		anchor.X = static_cast<short>(minCellX - minOffsetX);
		anchor.Y = static_cast<short>(minCellY - minOffsetY);
	}

	// FoundationOutside 的绝对外圈
	if (pBuilding->Type->FoundationOutside)
	{
		for (int i = 0; ; ++i)
		{
			const CellStruct offset = pBuilding->Type->FoundationOutside[i];
			if (offset.X == 0x7FFF && offset.Y == 0x7FFF)
			{
				break;
			}

			AddCandidate(CellStruct{
				static_cast<short>(anchor.X + offset.X),
				static_cast<short>(anchor.Y + offset.Y)
			});
		}
	}

	// 始终补 Foundation 的 8 邻格，保证 FoundationOutside 不完整时也有候选
	static const CellStruct neighbors[8] =
	{
		{ -1, -1 }, {  0, -1 }, {  1, -1 },
		{ -1,  0 },              {  1,  0 },
		{ -1,  1 }, {  0,  1 }, {  1,  1 }
	};

	for (CellClass* pFoundationCell : foundationCells)
	{
		if (!pFoundationCell) continue;
		const CellStruct center = pFoundationCell->MapCoords;
		for (const CellStruct& offset : neighbors)
		{
			AddCandidate(CellStruct{
				static_cast<short>(center.X + offset.X),
				static_cast<short>(center.Y + offset.Y)
			});
		}
	}

	if (candidateMap.empty())
	{
		unassigned.assign(foots.begin(), foots.end());
		return 0;
	}

	std::vector<CellClass*> candidates;
	candidates.reserve(candidateMap.size());
	for (auto& [key, pCell] : candidateMap)
	{
		candidates.push_back(pCell);
	}

	// 3. 每个 foot 直接找最近外圈格，设为目的地
	size_t moved = 0;
	for (FootClass* pFoot : foots)
	{
		if (!pFoot || !pFoot->IsAlive || pFoot->Health <= 0 || pFoot->InLimbo)
		{
			unassigned.push_back(pFoot);
			continue;
		}

		const CellStruct from = pFoot->GetMapCoords();
		CellClass* pBest = nullptr;
		int bestDistance = INT_MAX;

		for (CellClass* pCell : candidates)
		{
			if (!pCell) continue;
			const int dx = pCell->MapCoords.X - from.X;
			const int dy = pCell->MapCoords.Y - from.Y;
			const int distance = dx * dx + dy * dy;
			if (distance < bestDistance)
			{
				bestDistance = distance;
				pBest = pCell;
			}
		}

		if (!pBest)
		{
			unassigned.push_back(pFoot);
			continue;
		}

		pFoot->SetDestination(pBest, true);
		pFoot->QueueMission(Mission::Move, true);
		++moved;
	}

	return moved;
}
bool PlacementManager::SetCallbacks(BuildingClass* pBuilding,
	std::function<void(BuildingClass*)> onPlaced,
	std::function<void(BuildingClass*)> onFailed,
	TechnoClass* callbackOwner)
{
	for (PendingBuildingPlacement& item : _pendingPlacements)
	{
		if (item.Building == pBuilding)
		{
			item.OnPlaced = std::move(onPlaced);
			item.OnFailed = std::move(onFailed);
			item.CallbackOwner = callbackOwner;
			return true;
		}
	}
	return false;
}

void PlacementManager::OnObjectUnInit(EventSystem* sender, Event e, void* args)
{
	(void)sender;
	(void)e;
	ObjectClass* object = static_cast<ObjectClass*>(args);
	if (!object)
	{
		return;
	}
	for (auto it = _pendingPlacements.begin(); it != _pendingPlacements.end();)
	{
		if (it->Building == object)
		{
			it = _pendingPlacements.erase(it);
			continue;
		}
		if (it->CallbackOwner == object)
		{
			it->CallbackOwner = nullptr;
			it->OnPlaced = nullptr;
			it->OnFailed = nullptr;
		}
		++it;
	}
}

void PlacementManager::Update(EventSystem* sender, Event e, void* args)
{
	// 只在 LogicUpdateEvent 的 late 阶段处理：对象 Update 完，单位已移动
	if (args != EventArgsLate)
	{
		return;
	}
	Tick();
}

void PlacementManager::Clear(EventSystem* sender, Event e, void* args)
{
	// 场景/读档清理只丢指针，对象由场景类统一释放
	ClearAll(false);
}

void PlacementManager::SaveQueue(EventSystem* sender, Event e, void* args)
{
	SaveGameEventArgs* arg = static_cast<SaveGameEventArgs*>(args);
	if (arg && arg->IsStartInStream())
	{
		// 存档前把还在等待的建筑全部强制放下，避免 limbo 建筑被写进存档
		Flush();
	}
}

void PlacementManager::LoadQueue(EventSystem* sender, Event e, void* args)
{
	// 队列没有写入存档；读档后只清运行时残留
	ClearAll(false);
}

void PlacementManager::Tick()
{
	// 先把当前队列摘出来再处理：Place/OnPlaced 里可能触发新的 GiftBox
	// 并 Enqueue，直接遍历原 vector 会被 reallocate 打爆迭代器。
	std::vector<PendingBuildingPlacement> pending;
	pending.swap(_pendingPlacements);

	for (PendingBuildingPlacement& item : pending)
	{
		// 对象退出事件会移除已销毁建筑；已被别处放置的建筑不再等待
		if (!item.Building || !item.Building->InLimbo)
		{
			continue;
		}

		++item.WaitedFrames;

		// 先等地面清空；超时则取消本次放置，不能把仍被占用的地基强行盖上去。
		const bool foundationReady = !item.IsReady || item.IsReady();
		if (!foundationReady)
		{
			if (item.WaitedFrames < item.MaxWaitFrames)
			{
				_pendingPlacements.push_back(std::move(item));
				continue;
			}

			Debug::Log("[PlacementManager] placement timeout building=%p waited=%d max=%d\n",
				item.Building, item.WaitedFrames, item.MaxWaitFrames);
			if (item.OnFailed)
			{
				item.OnFailed(item.Building);
			}
			else if (item.Building && item.Building->InLimbo)
			{
				item.Building->UnInit();
			}
			continue;
		}

		bool placed = item.Place && item.Place();
		if (placed)
		{
			if (item.OnPlaced)
			{
				item.OnPlaced(item.Building);
			}
		}
		else
		{
			Debug::Log("[PlacementManager] failed to place building %p\n", item.Building);
			if (item.OnFailed)
			{
				item.OnFailed(item.Building);
			}
			else if (item.Building && item.Building->InLimbo)
			{
				item.Building->UnInit();
			}
		}
	}
}

void PlacementManager::Flush()
{
	// Place 里可能再触发 GiftBox Enqueue，分几轮把新入队的也放掉
	for (int pass = 0; pass < 8 && !_pendingPlacements.empty(); ++pass)
	{
		std::vector<PendingBuildingPlacement> pending;
		pending.swap(_pendingPlacements);

		for (PendingBuildingPlacement& item : pending)
		{
			if (!item.Building || !item.Building->InLimbo)
			{
				continue;
			}

			bool placed = item.Place && item.Place();
			if (placed)
			{
				if (item.OnPlaced)
				{
					item.OnPlaced(item.Building);
				}
			}
			else
			{
				Debug::Log("[PlacementManager] flush failed to place building %p\n", item.Building);
				if (item.OnFailed)
				{
					item.OnFailed(item.Building);
				}
				else if (item.Building && item.Building->InLimbo)
				{
					item.Building->UnInit();
				}
			}
		}
	}

	// 极端情况（嵌套超过 8 层）：清掉剩余 limbo 建筑，避免进存档
	ClearAll(true);
}

void PlacementManager::ClearAll(bool uninit)
{
	if (uninit)
	{
		for (PendingBuildingPlacement& item : _pendingPlacements)
		{
			if (item.Building && item.Building->InLimbo)
			{
				item.Building->UnInit();
			}
		}
	}
	_pendingPlacements.clear();
}
