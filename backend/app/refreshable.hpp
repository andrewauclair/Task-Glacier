#pragma once

// a tab in the main window
class Refreshable
{
public:
	virtual ~Refreshable() = default;

	// called after anything has changed
	virtual void refresh() = 0;
};
