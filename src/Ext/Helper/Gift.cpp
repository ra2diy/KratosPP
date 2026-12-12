#include "Gift.h"
#include "MathEx.h"
#include "StringEx.h"
#include "Scripts.h"

#include <Unsorted.h>
#include <JumpjetLocomotionClass.h>
#include <FootClass.h>
#include <UnitClass.h>
#include <RulesClass.h>

#include <Utilities/Debug.h>

#include <Ext/Helper/MathEx.h>
#include <Ext/Helper/Physics.h>
#include <Ext/Helper/Status.h>

#include <Extension/TechnoExt.h>
#include <Ext/TechnoType/TechnoStatus.h>

#include <Ext/EffectType/Effect/CrateBuffData.h>

#include <Ext/Common/PlacementManager.h>




bool TryPutTechno(TechnoClass* pTechno, CoordStruct location, CellClass* pCell, bool virtualUnit, bool forceCreate, bool noBuildup, bool boomBuilding, BuildingClass* pExclude, bool* pDeferred, const CellStruct* pAnchor, bool legacyMobile, int placementWaitFrames)
{
	if (pDeferred)
	{
		*pDeferred = false;
	}

	if (!pTechno)
	{
		return false;
	}

	if (!pCell && !(pCell = MapClass::Instance->TryGetCellAt(location)))
	{
		return false;
	}

	pTechno->OnBridge = pCell->ContainsBridge();

	BuildingClass* pBuilding = abstract_cast<BuildingClass*, true>(pTechno);
	const bool realBuilding = pBuilding && !virtualUnit && pBuilding->Type->Foundation != Foundation::_0x0;

	if (realBuilding)
	{
		bool deferred = false;
		const bool result = PlacementManager::PutBuilding(pBuilding, location, pCell, forceCreate, noBuildup, boomBuilding, pExclude, deferred, pAnchor, placementWaitFrames);
		if (pDeferred)
		{
			*pDeferred = deferred;
		}
		if (!result)
		{
			return false;
		}

		// 不要再调 DiscoveredBy：
		// BuildingClass::Unlimbo (0x440580) 内部已经按 PlayerPtr/OwningPlayer 调过
		// Techno_198(DiscoveredBy)；而 DiscoveredBy (0x44D5D0) 在
		// CurrentMission/QueuedMission 都不是 Construction 时会直接 Place(0)，
		// 把建筑瞬间完工（没有建造动画）。
		if (pBuilding->Owner)
		{
			pBuilding->Owner->RecheckTechTree = true;
		}

		return true;
	}

	// GiftBox 移动礼物：恢复旧路径。旧实现直接 Unlimbo + SetLocation，
	// 不因 Unlimbo 返回 false 丢弃礼物；找格由引擎 Unlimbo 负责。
	if (legacyMobile)
	{
		const DWORD occFlags = pCell->OccupationFlags;
		CoordStruct xyz = pCell->GetCoordsWithBridge();
		if (pTechno->WhatAmI() == AbstractType::Infantry)
		{
			const int x = xyz.X;
			const int y = xyz.Y;
			const int dX = location.X - x;
			const int dY = location.Y - y;
			if (dX > 0 && dY < 0)
			{
				xyz = CoordStruct{ x + 64, y - 64 };
			}
			else if (dX < 0 && dY > 0)
			{
				xyz = CoordStruct{ x - 64, y + 64 };
			}
			else if (dX > 0 && dY > 0)
			{
				xyz = CoordStruct{ x + 64, y + 64 };
			}
		}
		{
			ScenarioInitScope scope;
			pTechno->Unlimbo(xyz, DirType::East);
		}
		if (virtualUnit)
		{
			pCell->OccupationFlags = occFlags;
		}
		xyz.Z = location.Z;
		pTechno->SetLocation(xyz);
		return true;
	}

	// 单位 / 步兵 / 虚拟建筑
	CoordStruct placedCoords;
	if (!PlacementManager::PutMobile(pTechno, pCell, virtualUnit, forceCreate, placedCoords))
	{
		return false;
	}

	if (pBuilding)
	{
		PlacementManager::FinalizeVirtualBuilding(pBuilding);
		if (pBuilding->Owner)
		{
			pBuilding->Owner->RecheckTechTree = true;
		}
	}

	// 单位与虚拟建筑落到格子中心，Z 用调用方给的高度
	placedCoords.Z = location.Z;
	pTechno->SetLocation(placedCoords);

	return true;
}


TechnoClass* CreateAndPutTechno(TechnoTypeClass* pType, HouseClass* pHouse, CoordStruct location, CellClass* pCell, bool noBuildup, bool boomBuilding, BuildingClass* pExclude, bool* pDeferred, const CellStruct* pAnchor, bool legacyMobile, int placementWaitFrames)
{
	if (!pType)
	{
		return nullptr;
	}

	TechnoClass* pTechno = abstract_cast<TechnoClass*, true>(pType->CreateObject(pHouse));
	Debug::Log("[PlacementTrace] tryput anchor=%p cell=%d,%d\n",
		pAnchor, pAnchor ? pAnchor->X : -1, pAnchor ? pAnchor->Y : -1);
	if (pTechno && TryPutTechno(pTechno, location, pCell, false, true, noBuildup, boomBuilding, pExclude, pDeferred, pAnchor, legacyMobile, placementWaitFrames))
	{
		return pTechno;
	}
	if (pTechno)
	{
		pTechno->UnInit();
	}
	return nullptr;
}

TechnoClass* CreateAndPutTechno(std::string id, HouseClass* pHouse, CoordStruct location, CellClass* pCell, bool noBuildup, bool boomBuilding, BuildingClass* pExclude, bool* pDeferred, const CellStruct* pAnchor, bool legacyMobile, int placementWaitFrames)
{
	if (IsNotNone(id))
	{
		TechnoTypeClass* pType = TechnoTypeClass::Find(id.c_str());
		if (pType)
		{
			return CreateAndPutTechno(pType, pHouse, location, pCell, noBuildup, boomBuilding, pExclude, pDeferred, pAnchor, legacyMobile, placementWaitFrames);
		}
	}
	return nullptr;
}

bool RealReleaseGift(std::string id, ObjectClass* pOwner, HouseClass* pHouse,
	CoordStruct location, // 预订投放位置
	CellClass* pCell, // 预订投放位置的格子
	std::vector<CellStruct> cellOffsets, // 随机格子的范围
	bool emptyCell, // 是否空格子再投放
	TechnoTypeClass*& pGiftType, // 礼物的类型
	TechnoClass*& pGift, // 礼物本体
	CoordStruct& putLocation, // 礼物的投放位置
	CellClass*& pPutCell, // 礼物投放的格子
	bool noBuildup, // 不播放建造动画
	bool boomBuilding, // 炸掉建筑
	bool* pDeferred, // 是否延迟放置
	bool place // false = 只创建，不放置
)
{
	pGiftType = nullptr;
	pGift = nullptr;
	if (pDeferred)
	{
		*pDeferred = false;
	}
	putLocation = location;
	pPutCell = pCell;
	CellStruct centerCellPos = pCell->MapCoords;
	if (IsNotNone(id) && (pGiftType = TechnoTypeClass::Find(id.c_str())) != nullptr)
	{
		int max = cellOffsets.size();
		for (int i = 0; i < max; i++)
		{
			int index = Random::RandomRanged(0, max - 1);
			CellStruct offset = cellOffsets[index];
			CellStruct targetCellPos = centerCellPos + offset;
			// 检查目标格子是否可用
			if (CellClass* pTargetCell = MapClass::Instance->TryGetCellAt(targetCellPos))
			{
				if (pTargetCell->IsClearToMove(pGiftType->SpeedType, pGiftType->MovementZone, !emptyCell, !emptyCell))
				{
					pPutCell = pTargetCell;
					putLocation = pTargetCell->GetCoordsWithBridge();
					break;
				}
			}
		}

		if (place)
		{
			BuildingClass* pHost = abstract_cast<BuildingClass*, true>(pOwner);
			// 立即投送
			pGift = CreateAndPutTechno(pGiftType, pHouse, putLocation, pPutCell, noBuildup, boomBuilding, pHost, pDeferred);
		}
		else
		{
			// 只创建：先保持 limbo，等继承完成、宿主让格后再放置
			pGift = abstract_cast<TechnoClass*, true>(pGiftType->CreateObject(pHouse));
			if (pGift)
			{
				pGift->OnBridge = pPutCell->ContainsBridge();
			}
		}
	}

	return pGift != nullptr;
}


BoxStateCache GiftBoxStateCache(GiftBoxData data)
{
	BoxStateCache boxState;
	// boxState.Location = pBullet->GetCoords();
	boxState.RandomRange = data.RandomRange;
	boxState.EmptyCell = data.EmptyCell;
	boxState.Remove = data.Remove;

	// boxState.CurrentMission = currentMission;
	boxState.ForceMission = data.ForceMission;
	// boxState.pTarget = pTarget;
	boxState.InheritTarget = data.InheritTarget;
	boxState.InheritPassenger = data.InheritPassenger;
	boxState.IsTransfrom = data.IsTransform;

	// boxState.pDest = pFocus;
	// boxState.pFocus = pFocus;
	boxState.Scatter = !data.Remove || data.ForceMission == Mission::Move;

	boxState.SameDir = data.IsTransform;
	// boxState.BodyDir = BodyDir;
	// boxState.TurretDir = TurretDir;

	// boxState.Group = Group;
	// boxState.IsSelected = IsSelected;
	// boxState.CrateBuff = CrateBuff;

	// boxState.pHouse = pSourceHouse;

	boxState.RemoveEffects = data.RemoveEffects;
	boxState.AttachEffects = data.AttachEffects;
	boxState.AttachChances = data.AttachChances;

	boxState.NoBuildup = data.NoBuildup;
	boxState.BoomBuilding = data.BoomBuilding;
	return boxState;
}

void ReleaseGifts(std::vector<std::string> gifts, GiftBoxEntity data, BoxStateCache boxState, std::function<void(TechnoClass*, TechnoStatus*&, AttachEffect*&)> inheritFun)
{
	CoordStruct location = boxState.Location;
	CellClass* pCell = MapClass::Instance->TryGetCellAt(location);
	if (!pCell)
	{
		return;
	}

	HouseClass* pHouse = boxState.pHouse;
	Mission currentMission = boxState.CurrentMission;
	Mission forceMission = boxState.ForceMission;
	AbstractClass* pDest = boxState.pDest;
	AbstractClass* pFocus = boxState.pFocus;
	AbstractClass* pTarget = boxState.pTarget;
	bool scatter = boxState.Scatter;
	bool noBuildup = boxState.NoBuildup;
	bool boomBuilding = boxState.BoomBuilding;

	CellStruct cellPos = pCell->MapCoords;
	std::vector<CellStruct> cellOffsets{};
	if (boxState.RandomRange > 0)
	{
		auto const range = static_cast<size_t>(boxState.RandomRange + 0.99);
		for (CellSpreadEnumerator it(boxState.RandomRange); it; ++it)
		{
			cellOffsets.push_back(*it);
		}
	}

	struct PendingGift
	{
		TechnoClass* Gift = nullptr;
		TechnoTypeClass* Type = nullptr;
		CellClass* Cell = nullptr;
		CoordStruct Location{};
		TechnoStatus* Status = nullptr;
		AttachEffect* AEM = nullptr;
		bool NoBuildup = false;
		bool BoomBuilding = true;
		CellStruct Anchor{};
		bool HasAnchor = false;
	};

	std::vector<PendingGift> pending;
	pending.reserve(gifts.size());

	// 阶段 1：只创建，不放置；继承必须在宿主 Limbo/删除之前完成
	for (const std::string& id : gifts)
	{
		TechnoTypeClass* pGiftType = nullptr;
		TechnoClass* pGift = nullptr;
		CoordStruct putLocation = location;
		CellClass* pPutCell = pCell;
		bool ignored = false;

		if (!RealReleaseGift(id, boxState.pOwner, pHouse,
			location, pCell, cellOffsets, boxState.EmptyCell,
			pGiftType, pGift, putLocation, pPutCell,
			noBuildup, boomBuilding, &ignored, false))
		{
			Debug::Log("Warning: Gift box release gift failed, unknown TechnoType [%s]\n", id.c_str());
			continue;
		}

		TechnoStatus* pGiftStatus = GetStatus<TechnoExt, TechnoStatus>(pGift);
		if (boxState.SameDir)
		{
			pGift->PrimaryFacing.SetCurrent(boxState.BodyDir);
			pGift->SecondaryFacing.SetCurrent(boxState.TurretDir);
			if (pGiftStatus && pGiftStatus->IsJumpjet())
			{
				FootClass* pGiftFoot = abstract_cast<FootClass*, true>(pGift);
				if (pGiftFoot && pGiftFoot->Locomotor)
				{
					JumpjetLocomotionClass* pLoco = dynamic_cast<JumpjetLocomotionClass*>(pGiftFoot->Locomotor.get());
					if (pLoco)
					{
						pLoco->LocomotionFacing.SetCurrent(boxState.BodyDir);
					}
				}
			}
			pGift->Group = boxState.Group;
			if (!boxState.BoxIsBullet && pGiftStatus)
			{
				pGiftStatus->CrateBuff = boxState.CrateBuff;
			}
		}

		AttachEffect* giftAEM = GetAEManager<TechnoExt>(pGift);
		inheritFun(pGift, pGiftStatus, giftAEM);

		if (boxState.InheritPassenger != PassengerInheritMode::None)
		{
			if (TechnoClass* pBox = abstract_cast<TechnoClass*>(boxState.pOwner))
			{
				InheritPassengers(pBox, pGift, boxState.InheritPassenger);
			}
		}

		CellStruct giftAnchor{};
		bool hasGiftAnchor = false;
		BuildingClass* pGiftBuilding = abstract_cast<BuildingClass*, true>(pGift);
		BuildingClass* pHostBuilding = abstract_cast<BuildingClass*>(boxState.pOwner);

		CellStruct hostRef{};
		bool hasHostRef = false;
		if (pHostBuilding)
		{
			// 宿主的 MCV/收起参考格：6x4 时是 (1,1)，不是 foundation 中心。
			hostRef = PlacementManager::GetHostBuildingAnchor(pHostBuilding);
			hasHostRef = true;
		}

		if (pGiftBuilding && hasHostRef)
		{
			// 建筑变建筑：以宿主的参考格作为目标的放置中心。
			// 1x1 目标 -> 参考格；6x4/4x4 等 >2 目标 -> 参考格 -1。
			giftAnchor = PlacementManager::GetBuildingAnchor(pGiftBuilding, hostRef);
			hasGiftAnchor = true;
		}
		else if (hasHostRef)
		{
			// 建筑变单格单位：直接落在宿主参考格。
			if (CellClass* pUnitCell = MapClass::Instance->TryGetCellAt(hostRef))
			{
				pPutCell = pUnitCell;
				// 保留宿主原始坐标作为 PutMobile 的 wanted：
				// 步兵 GetInfantryCoords 用它计算格子内偏移，不能直接传格中心。
				putLocation = pHostBuilding->Location;
				pGift->OnBridge = pUnitCell->ContainsBridge();
			}
		}

		pending.push_back({ pGift, pGiftType, pPutCell, putLocation, pGiftStatus, giftAEM, noBuildup, boomBuilding, giftAnchor, hasGiftAnchor });

		// if (pHostBuilding)
		// {
		// 	const CoordStruct rawLoc = pHostBuilding->Location;
		// 	const CoordStruct getCoords = pHostBuilding->GetCoords();
		// 	const CellStruct mapCoords = pHostBuilding->GetMapCoords();
		// 	Debug::Log("[GiftAnchor] host=%s loc=(%d,%d) getCoords=(%d,%d) map=(%d,%d) hostWH=(%d,%d) ref=(%d,%d) gift=%s giftWH=(%d,%d) anchor=(%d,%d) putCell=(%d,%d)\n",
		// 		pHostBuilding->Type->ID,
		// 		rawLoc.X, rawLoc.Y,
		// 		getCoords.X, getCoords.Y,
		// 		mapCoords.X, mapCoords.Y,
		// 		pHostBuilding->Type->GetFoundationWidth(), pHostBuilding->Type->GetFoundationHeight(false),
		// 		hostRef.X, hostRef.Y,
		// 		pGiftType ? pGiftType->ID : "?",
		// 		pGiftBuilding ? pGiftBuilding->Type->GetFoundationWidth() : 0,
		// 		pGiftBuilding ? pGiftBuilding->Type->GetFoundationHeight(false) : 0,
		// 		giftAnchor.X, giftAnchor.Y,
		// 		pPutCell ? pPutCell->MapCoords.X : 0,
		// 		pPutCell ? pPutCell->MapCoords.Y : 0);
		// }
	}

	// 阶段 2：所有礼物创建/继承完成后，宿主再让格
	TechnoClass* pOwnerTechno = abstract_cast<TechnoClass*>(boxState.pOwner);
	if (boxState.Remove && pOwnerTechno && !pOwnerTechno->InLimbo
		&& pOwnerTechno->IsAlive && pOwnerTechno->Health > 0)
	{
		pOwnerTechno->Limbo();
	}

	BuildingClass* pHostBuilding = abstract_cast<BuildingClass*>(pOwnerTechno);
	BuildingClass* pExclude = boxState.Remove ? nullptr : pHostBuilding;

	// 阶段 3：放置
	for (PendingGift& item : pending)
	{
		bool deferred = false;
		if (!TryPutTechno(item.Gift, item.Location, item.Cell,
			false, true, item.NoBuildup, item.BoomBuilding, pExclude, &deferred,
			item.HasAnchor ? &item.Anchor : nullptr, true, 0))
		{
			Debug::Log("Warning: Gift box release gift failed to place [%s]\n", item.Type ? item.Type->ID : "?");
			item.Gift->UnInit();
			continue;
		}

		auto ApplyAE = [=]()
		{
			if (!item.AEM)
			{
				return;
			}

			item.AEM->Foreach([](Component* c) { c->ExtChanged(); });
			item.AEM->DetachByName(boxState.RemoveEffects, false);
			item.AEM->Attach(boxState.AttachEffects, boxState.AttachChances,
				false, item.Gift, pHouse);
		};

		auto ApplySelect = [=]()
		{
			if (boxState.IsSelected && item.Status)
			{
				item.Status->DisableSelectVoice = true;
				item.Gift->Select();
				item.Status->DisableSelectVoice = false;
			}
		};

		if (deferred)
		{
			auto ApplyPost = [=]()
			{
				ApplyAE();
				ApplySelect();

				if (forceMission != Mission::None && forceMission != Mission::Move)
				{
					item.Gift->QueueMission(forceMission, false);
				}
			};

			BuildingClass* pGiftBuilding = abstract_cast<BuildingClass*, true>(item.Gift);
			if (!pGiftBuilding || !PlacementManager::SetCallbacks(pGiftBuilding, [ApplyPost](BuildingClass*) mutable { ApplyPost(); }))
			{
				ApplyPost();
			}
		}
		else
		{
			ApplyAE();
			ApplySelect();

			if (forceMission != Mission::None && forceMission != Mission::Move)
			{
				item.Gift->QueueMission(forceMission, false);
				continue;
			}

			if (pTarget && boxState.InheritTarget && CanAttack(item.Gift, pTarget))
			{
				item.Gift->SetTarget(pTarget);
				item.Gift->QueueMission(currentMission, false);
				continue;
			}

			if (item.Status && item.Status->IsBuilding())
			{
				continue;
			}

			if (!pDest && !pFocus)
			{
				if (scatter || (item.Type && item.Type->BalloonHover))
				{
					CoordStruct scatterPos = item.Cell ? item.Cell->GetCoordsWithBridge() : CoordStruct::Empty;
					item.Gift->Scatter(scatterPos, true, false);
				}
				else if (boxState.IsTransfrom)
				{
					if (item.Gift->IsInAir())
					{
						if (!item.Type->ConsideredAircraft)
						{
							FallingDown(item.Gift, 0, false);
						}
						else if (item.Gift->What_Am_I() == AbstractType::Aircraft)
						{
							CoordStruct scatterPos = item.Cell ? item.Cell->GetCoordsWithBridge() : CoordStruct::Empty;
							item.Gift->Scatter(scatterPos, true, false);
						}
					}
				}
				scatter = true;
			}
			else
			{
				CoordStruct des = !pDest ? item.Location : pDest->GetCoords();
				if (pFocus)
				{
					item.Gift->SetFocus(pFocus);
					if (item.Status && item.Status->IsUnit())
					{
						des = pFocus->GetCoords();
					}
				}
				if (CellClass* pTargetCell = MapClass::Instance->TryGetCellAt(des))
				{
					item.Gift->SetDestination(pTargetCell, true);
					item.Gift->QueueMission(Mission::Move, true);
				}
				if (item.Gift->IsInAir() && item.Type && !item.Type->ConsideredAircraft)
				{
					FallingDown(item.Gift, 0, false);
				}
			}
		}
	}
}
std::vector<std::string> GetGiftList(GiftBoxEntity data)
{
	std::vector<std::string> gifts{};
	if (data.Enable)
	{
		int giftCount = data.Gifts.size();
		int numsCount = data.Nums.size();
		if (data.RandomType)
		{
			// 随机类型，将所有的数量限制加起来，总和为礼物数量
			int times = 1;
			if (numsCount > 0)
			{
				times = 0;
				for (int num : data.Nums)
				{
					times += num;
				}
			}
			// 计算权重
			int maxValue = 0;
			std::map<Point2D, int> targetPad = MakeTargetPad(data.RandomWeights, giftCount, maxValue);
			// 算出随机值，确认位置，取得序号，选出单位
			for (int i = 0; i < times; i++)
			{
				int index = Hit(targetPad, maxValue);
				// 计算概率
				if (Bingo(data.Chances, index))
				{
					std::string id = data.Gifts[index];
					if (IsNotNone(id))
					{
						gifts.emplace_back(id);
					}
				}
			}
		}
		else
		{
			// 指定类型，遍历礼物类型，取指定数量个
			for (int index = 0; index < giftCount; index++)
			{
				std::string id = data.Gifts[index];
				if (IsNotNone(id))
				{
					int times = 1;
					if (numsCount > 0 && index < numsCount)
					{
						times = data.Nums[index];
					}
					// 取指定数量个
					for (int i = 0; i < times; i++)
					{
						// 计算概率
						if (Bingo(data.Chances, index))
						{
							gifts.push_back(id); // 存copy
						}
					}
				}
			}
		}
	}
	return gifts;
}

void InheritPassengers(TechnoClass* pSource, TechnoClass* pTarget, PassengerInheritMode mode)
{
	if (!pSource || !pTarget || pSource == pTarget || mode == PassengerInheritMode::None)
	{
		return;
	}

	auto Rebind = [](TechnoClass* pOwner)
	{
		for (FootClass* pPassenger = pOwner->Passengers.FirstPassenger;
			pPassenger; pPassenger = abstract_cast<FootClass*>(pPassenger->NextObject))
		{
			pPassenger->Transporter = pOwner;
		}
	};

	auto AppendChain = [](PassengersClass& from, PassengersClass& to)
	{
		if (!from.FirstPassenger)
		{
			return;
		}

		FootClass* pTail = to.FirstPassenger;
		if (pTail)
		{
			while (pTail->NextObject)
			{
				FootClass* pNext = abstract_cast<FootClass*>(pTail->NextObject);
				if (!pNext)
				{
					break;
				}
				pTail = pNext;
			}
			pTail->NextObject = from.FirstPassenger;
		}
		else
		{
			to.FirstPassenger = from.FirstPassenger;
		}

		to.NumPassengers += from.NumPassengers;
		from.FirstPassenger = nullptr;
		from.NumPassengers = 0;
	};

	switch (mode)
	{
	case PassengerInheritMode::Add:
	{
		// 保留目标原有乘客，源链接在后面
		AppendChain(pSource->Passengers, pTarget->Passengers);
		Rebind(pTarget);
		break;
	}
	case PassengerInheritMode::Move:
	{
		// 清空目标后再放入源链；目标原有链换到源上
		PassengersClass sourcePassengers = pSource->Passengers;
		pSource->Passengers = pTarget->Passengers;
		pTarget->Passengers = sourcePassengers;
		Rebind(pSource);
		Rebind(pTarget);
		break;
	}
	case PassengerInheritMode::Copy:
	{
		// 按源链顺序复制一套单位，接到目标链尾部，源保持不变
		PassengersClass copies;
		FootClass* pCopyTail = nullptr;
		for (FootClass* pPassenger = pSource->Passengers.FirstPassenger;
			pPassenger; pPassenger = abstract_cast<FootClass*>(pPassenger->NextObject))
		{
			FootClass* pCopy = abstract_cast<FootClass*>(CopyTechno(pPassenger, pTarget->Owner));
			if (!pCopy)
			{
				continue;
			}

			pCopy->NextObject = nullptr;
			if (pCopyTail)
			{
				pCopyTail->NextObject = pCopy;
			}
			else
			{
				copies.FirstPassenger = pCopy;
			}
			pCopyTail = pCopy;
			++copies.NumPassengers;
		}

		AppendChain(copies, pTarget->Passengers);
		Rebind(pTarget);
		break;
	}
	default:
		break;
	}
}

AttachEffect* InheritAE(TechnoStatus* pBoxStatus, TechnoStatus*& pGiftStatus)
{
	if (!pBoxStatus || !pBoxStatus->pTechno || !pGiftStatus || !pGiftStatus->pTechno)
	{
		Debug::Log("Error: InheritAE invalid status/techno.\n");
		return nullptr;
	}

	// 复制除了giftBox之外的状态机
	pBoxStatus->InheritedStatsTo(pGiftStatus);
	// 获取根组件
	Component* giftGO = pGiftStatus->GetParent();
	Component* boxGO = pBoxStatus->GetParent();
	if (!giftGO || !boxGO)
	{
		Debug::Log("Error: InheritAE missing GameObject.\n");
		return nullptr;
	}
	// 交换AE管理器
	AttachEffect* boxAEM = boxGO->GetComponent<AttachEffect>();
	AttachEffect* giftAEM = giftGO->GetComponent<AttachEffect>();
	if (!boxAEM || !giftAEM)
	{
		Debug::Log("Error: InheritAE missing AE manager, box=%p gift=%p.\n", boxAEM, giftAEM);
		return nullptr;
	}
	// 第一遍：标记变形/替换时不保留的AE（DiscardOnTransform=true）、GiftBox/Transform型AE、
	// 以及目标类型不适用的AE（CanAffectType），统一等待清理
	boxAEM->ForeachChild([&](Component* c) {
		if (auto ae = dynamic_cast<AttachEffectScript*>(c))
		{
			if (ae->AEData.DiscardOnTransform || ae->AEData.GiftBox.Enable || ae->AEData.Transform.Enable
				|| !ae->AEData.CanAffectType(pGiftStatus->pTechno))
			{
				ae->TimeToDie();
			}
		}
		});
	boxAEM->CheckDurationAndDisable(true);
	boxAEM->ClearDisableComponent();
	// 第二遍：幸存者重绑到新单位。来源为源单位的AE，pSource和新单位的所属一起修正；
	// DeploysInto 源与目标必然同属，GiftBox 可能由异所属的AE附加，因此统一采用新单位的实际Owner
	boxAEM->ForeachChild([&](Component* c) {
		if (auto ae = dynamic_cast<AttachEffectScript*>(c))
		{
			if (ae->pSource == pBoxStatus->pTechno)
			{
				ae->InheritedTo(pGiftStatus->pTechno, pGiftStatus->pTechno->Owner);
			}
		}
		});
	// 移动AE管理器（组件级原子操作，内部自动脱离旧父并递归重绑新父的_extData）
	// 先记录两个管理器在原GO中的位置，交换时保持各自的顺序位置
	int boxIndex = boxAEM->GetIndexInParent();
	int giftIndex = giftAEM->GetIndexInParent();
	if (!boxAEM->MoveTo(giftGO, boxIndex))
	{
		Debug::Log("Error: InheritAE failed to move box AE manager [%s]%p to gift GO.\n", boxAEM->thisName.c_str(), boxAEM);
		return nullptr;
	}
	if (!giftAEM->MoveTo(boxGO, giftIndex))
	{
		Debug::Log("Error: InheritAE failed to move gift AE manager [%s]%p to box GO, rollback box AE manager.\n", giftAEM->thisName.c_str(), giftAEM);
		// 回滚第一个移动，保证两个管理器都留在原父下
		boxAEM->MoveTo(boxGO, boxIndex);
		return nullptr;
	}
	// 通知被搬移的AE子树：管理器清TypeData缓存并触发DetachWhenTransform，
	// 子Effect（Animation/Stand等）据此把自身资源重绑到新单位。
	// 不再向整个GO广播ExtChanged，避免TechnoStatus等无关组件被重复InitExt
	boxAEM->Foreach([](Component* c)
	{
		c->ExtChanged();
	});

	return boxAEM;
}

