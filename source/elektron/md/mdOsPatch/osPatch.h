#pragma once

#include "mdLib/mdfirmware.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mdOsPatch
{
	// A custom OS that is published as a patch for the user's own official OS, in the format of em's firmware patches
	// (github.com/emuyia/ems-monomachine-firmware, "ems-firmware-patch-v1"): a recipe.json that builds the new OS from
	// pieces of the official one and the author's own bytes. Nothing of either is in this repository.

	// The recipes the editor knows, by their SHA-256; any other is refused
	struct Recipe
	{
		const char* name;
		md::MachineModel model;
		const char* sha256;
	};
	const std::vector<Recipe>& recipes();

	// The recipe with these bytes, or nullptr
	const Recipe* identify(const std::string& _recipeJson);

	// What the machine's flash holds with the patched OS in place of the official one in _official, the user's own image.
	// The official OS must be the one the recipe names (its SHA-256); every piece is checked to lie inside it.
	bool apply(std::vector<uint8_t>& _image, const std::vector<uint8_t>& _official, const std::string& _recipeJson, std::string& _error);
}
