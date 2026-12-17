#pragma once
#include "LoopScript.h"

namespace infocell::cli::induction {
std::vector<script::CandidateProgram> solve(const script::Pairs& pairs);
std::vector<script::CandidateProgram> proposePartial(const script::Pairs& pairs, int limit = 4);
}
