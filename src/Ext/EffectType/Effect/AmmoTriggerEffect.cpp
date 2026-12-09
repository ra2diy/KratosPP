#include "AmmoTriggerEffect.h"`r`n#include <algorithm>

#include <Ext/Helper/Finder.h>
#include <Ext/Helper/FLH.h>
#include <Ext/Helper/Scripts.h>
#include <Ext/Helper/Status.h>
#include <Ext/Skill/SkillStatus.h>

bool AmmoTriggerEffect::CanActive(double num, Point2D range)
{
	if (range.Y >= range.X)
	{
		return num >= range.X && (range.Y < 0 || num <= range.Y);
	}
	return true;
}

void AmmoTriggerEffect::Watch()
{
	TechnoClass* pTechno = abstract_cast<TechnoClass*, true>(pObject);
	if (!pTechno) return;

	double ammoValue = static_cast<double>(pTechno->Ammo);

	// key：0 = 无序号触发器（与 AmmoTrigger0 同槽），i = AmmoTrigger<i>；map 升序遍历
	for (auto& [actionIdx, entity] : Data->Actions)
	{
		if (CanActive(ammoValue, entity.Range))
		{
			// 命中时，按当前弹药数值缓存本次动作执行次数，后续修改弹药不影响本次执行
			int times = entity.TriggerNumTimes ? (int)ammoValue : 1;
			// 操作弹药
			if (entity.Num != 0)
			{
				double num = entity.Num;
				if (entity.NumType != AmmoType::Number)
				{
					ObjectClass* pFrom = pObject;
					switch (entity.NumFrom)
					{
					case AmmoTriggerWho::SOURCE:
						pFrom = abstract_cast<ObjectClass*>(AE->pSource);
						break;
					}
					if (pFrom && !IsDeadOrInvisible(pFrom))
					{
						switch (entity.NumType)
						{
						case AmmoType::HP:
							num = pFrom->Health;
							break;
						case AmmoType::MaxHP:
							if (entity.NumFrom != AmmoTriggerWho::ME)
							{
								num = pFrom->GetType()->Strength;
							}
							else
							{
								num = IsBullet() ? pFrom->Health : pFrom->GetType()->Strength;
							}
							break;
						case AmmoType::Ammo:
						{
							TechnoClass* pFromTech = abstract_cast<TechnoClass*, true>(pFrom);
							if (pFromTech) num = pFromTech->Ammo;
							break;
						}
						case AmmoType::MaxAmmo:
						{
							TechnoClass* pFromTech = abstract_cast<TechnoClass*, true>(pFrom);
							if (pFromTech) num = pFromTech->GetTechnoType()->Ammo;
							break;
						}
						}
					}
				}

				// 修改弹药时必须走引擎的 DecreaseAmmo/StartReloading，
				// 直接写 Ammo 会被下一次重装更新覆盖。
				int intNum = static_cast<int>(num);
				int maxAmmo = pTechno->GetTechnoType()->Ammo;
				if (maxAmmo > 0)
				{
					int current = pTechno->Ammo;
					if (current < 0)
					{
						int initial = pTechno->GetTechnoType()->InitialAmmo;
						if (initial < 0)
						{
							initial = maxAmmo;
						}
						current = std::clamp(initial, 0, maxAmmo);
						pTechno->Ammo = current;
					}

					auto applyAmmo = [&](int target)
					{
						target = std::clamp(target, 0, maxAmmo);
						const int oldAmmo = pTechno->Ammo;
						if (target < current)
						{
							for (int i = current; i > target; --i)
							{
								pTechno->DecreaseAmmo();
							}
							pTechno->StartReloading();
						}
						else if (target > current)
						{
							pTechno->Ammo = target;
						}
						current = target;
						if (oldAmmo != pTechno->Ammo)
						{
							SkillStatus::OnAmmoChanged(
								pTechno, oldAmmo, pTechno->Ammo);
						}
					};

					AmmoAction action = entity.Action;
					if (entity.ResetNum) action = AmmoAction::INIT;
					switch (action)
					{
					case AmmoAction::INIT:
						applyAmmo(intNum);
						break;
					case AmmoAction::ADD:
						applyAmmo(current + intNum);
						break;
					case AmmoAction::SUB:
						applyAmmo(current - intNum);
						break;
					case AmmoAction::MUL:
						applyAmmo(static_cast<int>(current * num));
						break;
					}
				}
			}

			// 附加AE
			if (entity.Attach)
			{
				AttachEffect* aeManager = AE->AEManager;
				switch (entity.AttachTo)
				{
				case AmmoTriggerWho::SOURCE:
					aeManager = GetAEManager<TechnoExt>(AE->pSource);
					break;
				}

				if (aeManager)
				{
					TechnoClass* pSource = AE->pSource;
					HouseClass* pSourceHouse = AE->pSourceHouse;
					switch (entity.AttachFrom)
					{
					case AmmoTriggerWho::ME:
						pSource = nullptr;
						pSourceHouse = nullptr;
						break;
					}
					// 附加AE，按当前弹药数值执行N次，能否附加由AE自身判断
					for (int i = 0; i < times; i++)
					{
						aeManager->Attach(entity.AttachEffects, entity.AttachChances, false, pSource, pSourceHouse);
					}
				}
			}

			// 移除AE
			if (entity.Remove)
			{
				AttachEffect* aeManager = AE->AEManager;
				switch (entity.RemoveWho)
				{
				case AmmoTriggerWho::SOURCE:
					aeManager = GetAEManager<TechnoExt>(AE->pSource);
					break;
				}

				if (aeManager)
				{
					// 移除AE，按当前弹药数值执行N次，能否移除由AE自身判断
					for (int i = 0; i < times; i++)
					{
						if (!entity.RemoveEffects.empty())
						{
							if (!entity.RemoveEffectsLevel.empty())
							{
								std::map<std::string, int> aeTypes;
								int idx = 0;
								int count = entity.RemoveEffects.size();
								for (std::string removeAE : entity.RemoveEffects)
								{
									int level = -1;
									if (idx < count)
									{
										level = entity.RemoveEffectsLevel[idx];
									}
									if (level > 0)
									{
										aeTypes[removeAE] = level;
									}
								}
								if (!aeTypes.empty())
								{
									aeManager->DetachByName(aeTypes, entity.RemoveEffectsSkipNext);
								}
							}
							else
							{
								aeManager->DetachByName(entity.RemoveEffects, entity.RemoveEffectsSkipNext);
							}
						}
						if (!entity.RemoveEffectsWithMarks.empty())
						{
							aeManager->DetachByMarks(entity.RemoveEffectsWithMarks, entity.RemoveEffectsSkipNext);
						}
					}
				}
			}

			// 触发次数限制
			if (entity.TriggeredTimes > 0)
			{
				_count[actionIdx]++;
				if (_count[actionIdx] >= entity.TriggeredTimes)
				{
					Deactivate();
					AE->TimeToDie();
					return;
				}
			}
		}
	}
}

void AmmoTriggerEffect::OnUpdate()
{
	if (!AE->OwnerIsDead())
	{
		Watch();
	}
}

void AmmoTriggerEffect::OnWarpUpdate()
{
	if (!AE->OwnerIsDead())
	{
		Watch();
	}
}
