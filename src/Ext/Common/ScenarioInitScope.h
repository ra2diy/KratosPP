#pragma once

// RAII guard for Unsorted::ScenarioInit.
// The engine checks ScenarioInit to decide whether an object is being
// initialized/placed (skip placement checks, create building anims, etc.).
// Keep the scope as narrow as possible: only around the exact engine call.
class ScenarioInitScope final
{
public:
	ScenarioInitScope() noexcept;
	~ScenarioInitScope() noexcept;

	ScenarioInitScope(const ScenarioInitScope&) = delete;
	ScenarioInitScope& operator=(const ScenarioInitScope&) = delete;
	ScenarioInitScope(ScenarioInitScope&&) = delete;
	ScenarioInitScope& operator=(ScenarioInitScope&&) = delete;
};
