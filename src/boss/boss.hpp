#pragma once
#include "core/contract.hpp"

void bossStart(World&);
void bossUpdate(World&, float dt);
void bossDraw(const World&);
bool bossDone();
