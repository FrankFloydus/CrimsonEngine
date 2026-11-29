#pragma once

#ifdef TOOLS_ENABLED

#include "scene/gui/option_button.h"

class CrimsonAuthoringOptionPicker : public OptionButton {
	void _fit_popup_to_parent();

public:
	CrimsonAuthoringOptionPicker();
};

#endif // TOOLS_ENABLED
