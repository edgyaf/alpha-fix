/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 *
 *  alpha-fix by edgy.
 *
 *  Why: the 0.3.7-R1 and R2 clients draw every textdraw twice a frame. They hook
 *  the end of CHud::DrawScriptText (0x58C080), which GTA calls once from
 *  CHud::Draw and once from CHud::DrawAfterFade. Render2dStuff flushes the font
 *  buffer (RenderFontBuffer) between the two, so one frame draws, per textdraw:
 *
 *      box, shadow/outline, text,   box, shadow/outline, text
 *
 *  (CSprite2d::DrawRect draws the box at once; the text and its shadow go
 *  through the font buffer). Newer clients draw each textdraw once, so
 *  semi-transparent textdraws look lighter on them. This component changes
 *  the alpha of the colours sent to newer clients so that one draw gives the
 *  same result as R1/R2's two.
 *
 *  Drawing a layer of alpha a twice gives alpha 1 - (1 - a)^2 = a (2 - a). When
 *  the second pass' box and shadow also cover the first pass' text, the text's
 *  share of the final pixel is
 *
 *      a_t (1 + (1 - a_t)(1 - a_s)(1 - a_b))
 *
 *  (a_t text, a_s shadow/outline, a_b box; a layer that is not drawn counts as
 *  0). With one draw that share is the text's own alpha, so that is the value
 *  sent. The same goes for the shadow over the box, and for the box itself
 *  (nothing under it: a_b (2 - a_b)).
 */

#include <algorithm>
#include <cmath>

#include <sdk.hpp>
#include <bitstream.hpp>

namespace
{

constexpr int RPC_TOGGLE_SELECT_TD = 83;
constexpr int RPC_SHOW_TEXT_DRAW = 134;

// ShowTextDraw RPC (TextDrawTransmit, preceded by the textdraw id):
// u16 id, u8 flags, f32 letterWidth, f32 letterHeight, u32 letterColour,
// f32 lineWidth, f32 lineHeight, u32 boxColour, u8 shadow, u8 outline,
// u32 backgroundColour, u8 style, ...
constexpr int FLAGS_OFFSET = 16;
constexpr int LETTER_COLOUR_OFFSET = FLAGS_OFFSET + 8 + 32 + 32;
constexpr int BOX_COLOUR_OFFSET = LETTER_COLOUR_OFFSET + 32 + 32 + 32;
constexpr int SHADOW_OFFSET = BOX_COLOUR_OFFSET + 32;
constexpr int OUTLINE_OFFSET = SHADOW_OFFSET + 8;
constexpr int BACKGROUND_COLOUR_OFFSET = OUTLINE_OFFSET + 8;
constexpr int STYLE_OFFSET = BACKGROUND_COLOUR_OFFSET + 32;
constexpr int SHOW_TEXT_DRAW_MIN_BITS = STYLE_OFFSET + 8;

constexpr uint8_t FLAG_BOX = 1;
// Styles drawn as a sprite (TXD sprite, model preview) instead of as text.
constexpr uint8_t STYLE_SPRITE = 4;
constexpr uint8_t STYLE_PREVIEW_MODEL = 5;

// SelectTextDraw RPC, as the client reads it: bool enable, u32 hoverColour.
// The colour starts at bit 1, so it is not byte aligned.
constexpr int HOVER_COLOUR_OFFSET = 1;

float alphaOf(uint32_t colour)
{
	return ((colour >> 24) & 0xFF) / 255.0f;
}

uint32_t withAlpha(uint32_t colour, float alpha)
{
	const long value = std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
	return (colour & 0xFFFFFF) | (static_cast<uint32_t>(value) << 24);
}

// A colour drawn twice on its own: a (2 - a).
uint32_t doubleDrawn(uint32_t colour)
{
	const float a = alphaOf(colour);
	return withAlpha(colour, a * (2.0f - a));
}

// A colour drawn twice, with layers of total transmittance `below` (the
// product of 1 - alpha of the layers drawn under it in the same pass) drawn
// over the first draw by the second pass: a (1 + (1 - a) below).
uint32_t doubleDrawnOver(uint32_t colour, float below)
{
	const float a = alphaOf(colour);
	return withAlpha(colour, a * (1.0f + (1.0f - a) * below));
}

bool isNewClient(IPlayer* peer)
{
	if (peer == nullptr)
	{
		return false;
	}
	const StringView version = peer->getClientVersionName();
	return version != "0.3.7" && version != "0.3.7-R2";
}

// Bitstreams are MSB first within each byte.
bool getBit(const unsigned char* data, int bit)
{
	return (data[bit >> 3] & (0x80 >> (bit & 7))) != 0;
}

void setBit(unsigned char* data, int bit, bool value)
{
	const unsigned char mask = 0x80 >> (bit & 7);
	if (value)
	{
		data[bit >> 3] |= mask;
	}
	else
	{
		data[bit >> 3] &= ~mask;
	}
}

// Read the field at `bitOffset` without moving the stream's read pointer.
template <typename T>
bool readAt(NetworkBitStream& bs, int bitOffset, T& value)
{
	if (bs.GetNumberOfBitsUsed() < bitOffset + static_cast<int>(sizeof(T) * 8))
	{
		return false;
	}
	const int readOffset = bs.GetReadOffset();
	bs.SetReadOffset(bitOffset);
	bool ok;
	if constexpr (sizeof(T) == 1)
	{
		ok = bs.readUINT8(value);
	}
	else
	{
		ok = bs.readUINT32(value);
	}
	bs.SetReadOffset(readOffset);
	return ok;
}

// Overwrite the u32 at any bit offset. NetworkBitStream only supports byte
// aligned writes mid-stream, so encode the value in a scratch stream and copy
// its bits over.
bool writeUint32At(NetworkBitStream& bs, int bitOffset, uint32_t value)
{
	if (bitOffset < 0 || bs.GetNumberOfBitsUsed() < bitOffset + 32)
	{
		return false;
	}
	NetworkBitStream scratch;
	scratch.writeUINT32(value);
	const unsigned char* from = scratch.GetData();
	unsigned char* to = bs.GetData();
	for (int i = 0; i != 32; ++i)
	{
		setBit(to, bitOffset + i, getBit(from, i));
	}
	return true;
}

// SelectTextDraw: the hover colour replaces the letter colour of whichever
// textdraw is under the cursor; that textdraw's box and shadow are not known
// here, so treat the colour as drawn on its own.
void fixToggleSelect(NetworkBitStream& bs)
{
	uint32_t hover;
	if (readAt(bs, HOVER_COLOUR_OFFSET, hover))
	{
		writeUint32At(bs, HOVER_COLOUR_OFFSET, doubleDrawn(hover));
	}
}

void fixShowTextDraw(NetworkBitStream& bs)
{
	if (bs.GetNumberOfBitsUsed() < SHOW_TEXT_DRAW_MIN_BITS)
	{
		return;
	}

	uint8_t flags, shadow, outline, style;
	uint32_t letter, box, background;
	if (!readAt(bs, FLAGS_OFFSET, flags) || !readAt(bs, LETTER_COLOUR_OFFSET, letter)
		|| !readAt(bs, BOX_COLOUR_OFFSET, box) || !readAt(bs, SHADOW_OFFSET, shadow)
		|| !readAt(bs, OUTLINE_OFFSET, outline) || !readAt(bs, BACKGROUND_COLOUR_OFFSET, background)
		|| !readAt(bs, STYLE_OFFSET, style))
	{
		return;
	}

	if (style == STYLE_SPRITE || style == STYLE_PREVIEW_MODEL)
	{
		// Sprites ignore the box and the shadow: the letter colour tints the
		// texture, and the model preview's texture is cleared to the
		// background colour, so its empty texels have alpha a_bg * a_l.
		const uint32_t newLetter = doubleDrawn(letter);
		writeUint32At(bs, LETTER_COLOUR_OFFSET, newLetter);
		const float newLetterAlpha = alphaOf(newLetter);
		if (style == STYLE_PREVIEW_MODEL && newLetterAlpha > 0.0f)
		{
			const float x = alphaOf(background) * alphaOf(letter);
			writeUint32At(bs, BACKGROUND_COLOUR_OFFSET, withAlpha(background, x * (2.0f - x) / newLetterAlpha));
		}
		return;
	}

	// Text: drawn as box, then shadow/outline, then the letters.
	const bool hasBox = (flags & FLAG_BOX) != 0;
	const bool hasShadow = shadow != 0 || outline != 0;
	const float boxBelow = hasBox ? 1.0f - alphaOf(box) : 1.0f;
	const float shadowBelow = hasShadow ? 1.0f - alphaOf(background) : 1.0f;

	writeUint32At(bs, LETTER_COLOUR_OFFSET, doubleDrawnOver(letter, boxBelow * shadowBelow));
	if (hasBox)
	{
		writeUint32At(bs, BOX_COLOUR_OFFSET, doubleDrawn(box));
	}
	if (hasShadow)
	{
		writeUint32At(bs, BACKGROUND_COLOUR_OFFSET, doubleDrawnOver(background, boxBelow));
	}
}

struct ToggleSelectHandler final : public SingleNetworkOutEventHandler
{
	bool onSend(IPlayer* peer, NetworkBitStream& bs) override
	{
		if (isNewClient(peer))
		{
			fixToggleSelect(bs);
		}
		return true;
	}
};

struct ShowTextDrawHandler final : public SingleNetworkOutEventHandler
{
	bool onSend(IPlayer* peer, NetworkBitStream& bs) override
	{
		if (isNewClient(peer))
		{
			fixShowTextDraw(bs);
		}
		return true;
	}
};

} // namespace

class AlphaFixComponent final : public IComponent
{
private:
	ICore* core_ = nullptr;
	ToggleSelectHandler toggleSelectHandler_;
	ShowTextDrawHandler showTextDrawHandler_;

public:
	PROVIDE_UID(0x1ef6d421166e7564);

	~AlphaFixComponent()
	{
		if (core_)
		{
			for (INetwork* network : core_->getNetworks())
			{
				network->getPerRPCOutEventDispatcher().removeEventHandler(&toggleSelectHandler_, RPC_TOGGLE_SELECT_TD);
				network->getPerRPCOutEventDispatcher().removeEventHandler(&showTextDrawHandler_, RPC_SHOW_TEXT_DRAW);
			}
		}
	}

	StringView componentName() const override
	{
		return "Alpha Fix";
	}

	SemanticVersion componentVersion() const override
	{
		return SemanticVersion(1, 0, 0, 0);
	}

	void onLoad(ICore* c) override
	{
		core_ = c;
		// Run last, so the colours other handlers set are the ones that get fixed.
		for (INetwork* network : core_->getNetworks())
		{
			network->getPerRPCOutEventDispatcher().addEventHandler(&toggleSelectHandler_, RPC_TOGGLE_SELECT_TD, EventPriority_Lowest);
			network->getPerRPCOutEventDispatcher().addEventHandler(&showTextDrawHandler_, RPC_SHOW_TEXT_DRAW, EventPriority_Lowest);
		}
		core_->printLn("Alpha Fix loaded.");
	}

	void onInit(IComponentList* components) override
	{
	}

	void onReady() override
	{
	}

	void onFree(IComponent* component) override
	{
	}

	void free() override
	{
		delete this;
	}

	void reset() override
	{
	}
};

COMPONENT_ENTRY_POINT()
{
	return new AlphaFixComponent();
}
