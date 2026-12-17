#pragma once

#include "LoopScript.h"

namespace infocell::cli::correspondence {

std::optional<script::CandidateProgram> solve(const script::Pairs& train);

}
