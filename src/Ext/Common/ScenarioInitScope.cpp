#include "ScenarioInitScope.h"

#include <Unsorted.h>

ScenarioInitScope::ScenarioInitScope() noexcept
{
	++Unsorted::ScenarioInit;
}

ScenarioInitScope::~ScenarioInitScope() noexcept
{
	--Unsorted::ScenarioInit;
}
