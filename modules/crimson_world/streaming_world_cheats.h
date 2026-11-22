#pragma once

class Node;
class PlayerCharacter;

class StreamingWorldCheats {
	class CheatsPanel;
	CheatsPanel *panel = nullptr;

public:
	void setup(Node *p_parent);
	void toggle(PlayerCharacter *p_player);
	void close();
	bool is_open() const;
};
