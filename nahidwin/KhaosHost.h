// KhaosHost.h - Integracao completa com KHA-OS API v2 (Skyrim LE, Win32, D3D9 puro).
// Estilo alinhado ao tema do KHA OS (KhaosThemeAPI.h), atlas unico + DrawPrimitiveUP,
// janela arrastavel e redimensionavel, cursor proprio, switches ON(verde)/OFF(vermelho),
// barras deslizantes horizontais, botao Guardar, botao fechar [X], rato + teclado.
#pragma once

#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include "KhaosAPI.h"
#include "KhaosThemeAPI.h"

#pragma comment(lib, "gdi32.lib")

namespace KhaosHost
{
	typedef void (*VoidFn)();
	typedef void (*IntFn)(int);
	typedef void (*LogFn)(const char *);

	struct Callbacks
	{
		VoidFn	onConfigChanged;
		VoidFn	onRecoverGame;
		IntFn	onApplyProfile;
		VoidFn	onResetDefaults;
		LogFn	onLog;
	};

	inline Callbacks & Cbs()
	{
		static Callbacks s = { nullptr, nullptr, nullptr, nullptr, nullptr };
		return s;
	}

	inline volatile LONG & HostedFlag() { static volatile LONG s = 0; return s; }
	inline volatile LONG & OpenFlag()   { static volatile LONG s = 0; return s; }
	inline char * IniPathBuf()          { static char s[MAX_PATH] = { 0 }; return s; }

	inline void SetIniPath(const char * path)
	{
		if(path && path[0])
			strncpy_s(IniPathBuf(), MAX_PATH, path, _TRUNCATE);
	}

	inline void SetCallbacks(VoidFn onCfg, VoidFn onRecover, IntFn onProfile, VoidFn onReset, LogFn onLog = nullptr)
	{
		Callbacks & c = Cbs();
		c.onConfigChanged = onCfg;
		c.onRecoverGame   = onRecover;
		c.onApplyProfile  = onProfile;
		c.onResetDefaults = onReset;
		c.onLog           = onLog;
	}

	inline void Log(const char * msg)
	{
		if(Cbs().onLog && msg) Cbs().onLog(msg);
	}

	inline bool Query(KHAOS_PluginInfo * out)
	{
		if(!out || out->structSize < sizeof(KHAOS_PluginInfo) || out->apiVersion < KHAOS_API_VERSION_MIN)
			return false;
		out->apiVersion     = KHAOS_API_VERSION;
		out->structSize     = sizeof(KHAOS_PluginInfo);
		out->flags          = 0;
		out->pluginId       = "nahidwin";
		out->displayName    = "NahIDWin";
		out->category       = "Combat";
		out->dllName        = "NahIDWin.dll";
		out->originalHotkey = "None";
		out->description    = "Poise, Posture, Stamina, Parry e Deflect nativos";
		return true;
	}

	inline void SetHosted(bool hosted)
	{
		InterlockedExchange(&HostedFlag(), hosted ? 1 : 0);
		if(!hosted) InterlockedExchange(&OpenFlag(), 0);
	}

	inline bool IsMenuOpen()
	{
		return InterlockedCompareExchange(&OpenFlag(), 0, 0) != 0;
	}

	// ------------------------------------------------------------------ INI helpers
	inline int ReadIniI(const char * sec, const char * key, int def)
	{
		const char * p = IniPathBuf();
		if(!p[0]) return def;
		return (int)GetPrivateProfileIntA(sec, key, def, p);
	}

	inline float ReadIniF(const char * sec, const char * key, float def)
	{
		const char * p = IniPathBuf();
		if(!p[0]) return def;
		char buf[64] = { 0 };
		char dbuf[64] = { 0 };
		sprintf_s(dbuf, "%.4f", def);
		GetPrivateProfileStringA(sec, key, dbuf, buf, sizeof(buf), p);
		return (float)atof(buf);
	}

	inline void WriteIniI(const char * sec, const char * key, int val)
	{
		const char * p = IniPathBuf();
		if(!p[0]) return;
		char buf[32] = { 0 };
		sprintf_s(buf, "%d", val);
		WritePrivateProfileStringA(sec, key, buf, p);
	}

	inline void WriteIniF(const char * sec, const char * key, float val)
	{
		const char * p = IniPathBuf();
		if(!p[0]) return;
		char buf[32] = { 0 };
		sprintf_s(buf, "%.2f", val);
		WritePrivateProfileStringA(sec, key, buf, p);
	}

	// ------------------------------------------------------------------ Theme (synced from KHA-OS)
	struct Theme
	{
		DWORD bg;
		DWORD header;
		DWORD border;
		DWORD accent;
		DWORD text;
		DWORD muted;
		DWORD btn;
		DWORD btnHover;
		DWORD row;
		DWORD rowSel;
		DWORD track;
		DWORD onBg;
		DWORD offBg;
		DWORD tabBg;
		DWORD tabActive;
		uint32_t lastGen;

		Theme() :
			bg(0xEE141920u),
			header(0xFF1F2732u),
			border(0xFF3E4D60u),
			accent(0xFFD9BE7Fu),
			text(0xFFEDE7D6u),
			muted(0xFF9AA3ADu),
			btn(0xFF2B3746u),
			btnHover(0xFF3C4D63u),
			row(0xAA19202Au),
			rowSel(0xEE263447u),
			track(0xFF0E1319u),
			onBg(0xFF2D6A44u),
			offBg(0xFF7A3232u),
			tabBg(0xFF1C242Fu),
			tabActive(0xFF324863u),
			lastGen(0)
		{}
	};

	inline Theme & Thm() { static Theme s; return s; }

	inline DWORD Float4ToD3D(const float c[4], float overrideAlpha = -1.0f)
	{
		auto clamp255 = [](float v) -> DWORD {
			if(v < 0.0f) v = 0.0f;
			if(v > 1.0f) v = 1.0f;
			return (DWORD)(v * 255.0f + 0.5f);
		};
		const DWORD a = clamp255(overrideAlpha >= 0.0f ? overrideAlpha : c[3]);
		const DWORD r = clamp255(c[0]);
		const DWORD g = clamp255(c[1]);
		const DWORD b = clamp255(c[2]);
		return (a << 24) | (r << 16) | (g << 8) | b;
	}

	inline void RefreshTheme()
	{
		HMODULE khaos = GetModuleHandleA("KHAOS.dll");
		if(!khaos) return;
		auto getGen = (KHAOS_UI_GetThemeGenerationFn)GetProcAddress(khaos, "KHAOS_UI_GetThemeGeneration");
		auto getSnap = (KHAOS_UI_GetThemeSnapshotFn)GetProcAddress(khaos, "KHAOS_UI_GetThemeSnapshot");
		if(!getSnap) return;
		Theme & t = Thm();
		if(getGen)
		{
			const uint32_t gen = getGen();
			if(gen == t.lastGen && t.lastGen != 0) return;
			t.lastGen = gen;
		}
		KHAOS_UI_ThemeSnapshot snap;
		memset(&snap, 0, sizeof(snap));
		snap.apiVersion = KHAOS_UI_THEME_API_VERSION;
		snap.structSize = sizeof(snap);
		if(!getSnap(&snap)) return;
		if(snap.colorCount > KHAOS_UI_COLOR_WINDOW_BG)     t.bg        = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_WINDOW_BG], 0.94f);
		if(snap.colorCount > KHAOS_UI_COLOR_TITLE_BG)      t.header    = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_TITLE_BG], 0.98f);
		if(snap.colorCount > KHAOS_UI_COLOR_BORDER)        t.border    = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_BORDER], 0.95f);
		if(snap.colorCount > KHAOS_UI_COLOR_TEXT)          t.text      = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_TEXT], 1.0f);
		if(snap.colorCount > KHAOS_UI_COLOR_TEXT_DISABLED) t.muted     = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_TEXT_DISABLED], 1.0f);
		if(snap.colorCount > KHAOS_UI_COLOR_BUTTON)        t.btn       = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_BUTTON], 0.95f);
		if(snap.colorCount > KHAOS_UI_COLOR_BUTTON_HOVERED)t.btnHover  = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_BUTTON_HOVERED], 1.0f);
		if(snap.colorCount > KHAOS_UI_COLOR_TAB)           t.tabBg     = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_TAB], 0.90f);
		if(snap.colorCount > KHAOS_UI_COLOR_TAB_ACTIVE)    t.tabActive = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_TAB_ACTIVE], 1.0f);
		if(snap.colorCount > KHAOS_UI_COLOR_SLIDER_GRAB)   t.accent    = Float4ToD3D(snap.colors[KHAOS_UI_COLOR_SLIDER_GRAB], 1.0f);
	}

	// ------------------------------------------------------------------ Menu model
	enum ItemKind : int
	{
		kToggle = 0,
		kFloat  = 1,
		kInt    = 2,
		kChoice = 3,
		kAction = 4
	};

	enum ActionId : int
	{
		kActNone    = 0,
		kActRecover = 1,
		kActReset   = 2,
		kActProfile = 3
	};

	struct MenuItem
	{
		int          tab;
		ItemKind     kind;
		const char * label;
		const char * sec;
		const char * key;
		float        minV;
		float        maxV;
		float        step;
		float        defV;
		const char * fmt;
		const char * const * choices;
		int          choiceCount;
		ActionId     action;
	};

	inline const char * const * ChoicesProfile()
	{
		static const char * c[] = { "Easy", "Normal", "Hard" };
		return c;
	}

	inline const char * const * ChoicesExecStyle()
	{
		static const char * c[] = { "Vanilla/VioLens", "Vanilla + Script", "Kokusen" };
		return c;
	}

	inline const char * const * ChoicesStaggerMode()
	{
		static const char * c[] = { "Script (Papyrus)", "Nativo (DLL)" };
		return c;
	}

	inline int TabCount() { return 5; }
	inline const char * TabName(int tab)
	{
		switch(tab)
		{
			case 0: return "Geral";
			case 1: return "Parry/Block";
			case 2: return "Poise/Postura";
			case 3: return "Estamina";
			case 4: return "Avancado";
		}
		return "";
	}

	inline const std::vector<MenuItem> & Items()
	{
		static std::vector<MenuItem> list;
		if(!list.empty()) return list;

		// Aba 0: Geral
		list.push_back({ 0, kToggle, "Mod ativo",                 "Interruptores", "Mod",                 0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 0, kChoice, "Perfil de dificuldade",     "Difficulty",    "Profile",             0, 2, 1, 1, nullptr, ChoicesProfile(), 3, kActProfile });
		list.push_back({ 0, kToggle, "Dificuldade: Player",       "Difficulty",    "ManagePlayerDamage",  0, 1, 1, 0, nullptr, nullptr, 0, kActNone });
		list.push_back({ 0, kInt,    "Dano recebido (Player)",    "Difficulty",    "PlayerDamagePercent", 1, 500, 5, 100, "%d%%", nullptr, 0, kActNone });
		list.push_back({ 0, kToggle, "Dificuldade: NPC",          "Difficulty",    "ManageNpcDamage",     0, 1, 1, 0, nullptr, nullptr, 0, kActNone });
		list.push_back({ 0, kInt,    "Dano recebido (NPC)",       "Difficulty",    "NpcDamagePercent",    1, 500, 5, 100, "%d%%", nullptr, 0, kActNone });
		list.push_back({ 0, kChoice, "Execucoes (modalidade)",    "Execution",     "Style",               0, 2, 1, 0, nullptr, ChoicesExecStyle(), 3, kActNone });
		list.push_back({ 0, kToggle, "Executar com tecla E",      "Interruptores", "ExecuteKey",          0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 0, kAction, "Recuperar / restaurar jogo","",              "",                    0, 0, 0, 0, nullptr, nullptr, 0, kActRecover });

		// Aba 1: Parry & Bloqueio
		list.push_back({ 1, kToggle, "Parry ativo",               "Interruptores", "Parry",                          0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 1, kInt,    "Janela de parry",           "Parry",         "WindowMs",                       1000, 2000, 50, 1000, "%d ms", nullptr, 0, kActNone });
		list.push_back({ 1, kToggle, "Stagger niv.1 atacante",    "Parry",         "AttackerStagger",                0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 1, kToggle, "Deflect continuo (magia)",  "Interruptores", "Deflect",                        0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 1, kToggle, "Relancar magia (recast)",   "Magic",         "DeflectRecast",                  0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 1, kFloat,  "Estamina recup. no parry",  "Parry",         "DefenderStaminaRecoverFraction", 0.0f, 1.0f, 0.05f, 0.30f, "%.0f%%", nullptr, 0, kActNone });
		list.push_back({ 1, kToggle, "Sons nativos",              "Parry",         "NativeSound",                    0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 1, kToggle, "Faiscas (so no parry)",     "Parry",         "Effects",                        0, 1, 1, 1, nullptr, nullptr, 0, kActNone });

		// Aba 2: Poise & Postura
		list.push_back({ 2, kToggle, "Poise no jogador",          "Interruptores", "Player",          0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 2, kToggle, "Poise nos NPCs",            "Interruptores", "NPCs",            0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 2, kToggle, "Postura ativa",             "Interruptores", "Posture",         0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 2, kFloat,  "Dificuldade de postura",    "Posture",       "Difficulty",      0.25f, 3.0f, 0.05f, 1.0f, "x%.2f", nullptr, 0, kActNone });
		list.push_back({ 2, kFloat,  "Dano de guard break",       "GuardBreak",    "DamageMult",      1.0f, 3.0f, 0.05f, 1.1f, "x%.2f", nullptr, 0, kActNone });
		list.push_back({ 2, kFloat,  "Bleedout / exaustao",       "Posture",       "BleedOutSeconds", 1.0f, 10.0f, 0.5f, 4.0f, "%.1f s", nullptr, 0, kActNone });

		// Aba 3: Estamina & Exaustao
		list.push_back({ 3, kToggle, "Sistema de estamina",       "Interruptores", "Stamina",          0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 3, kToggle, "Regeneracao propria",       "Stamina",       "OwnRegen",         0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 3, kFloat,  "Taxa regen jogador",        "Stamina",       "PlayerStaminaRate",0.5f, 20.0f, 0.5f, 5.0f, "%.1f/s", nullptr, 0, kActNone });
		list.push_back({ 3, kToggle, "Custo por peso da arma",    "Stamina",       "WeightCost",       0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 3, kFloat,  "Custo base por golpe",      "Stamina",       "SwingBase",        0.0f, 30.0f, 0.5f, 5.0f, "%.1f", nullptr, 0, kActNone });
		list.push_back({ 3, kFloat,  "Custo por peso",            "Stamina",       "SwingPerWeight",   0.0f, 3.0f, 0.05f, 0.75f, "%.2f", nullptr, 0, kActNone });
		list.push_back({ 3, kFloat,  "Mult. ataque forte",        "Stamina",       "PowerMult",        1.0f, 3.0f, 0.05f, 1.40f, "x%.2f", nullptr, 0, kActNone });
		list.push_back({ 3, kFloat,  "Mult. bash",                "Stamina",       "BashWeightMult",   0.5f, 3.0f, 0.05f, 1.35f, "x%.2f", nullptr, 0, kActNone });
		list.push_back({ 3, kToggle, "Cobrar golpes de NPC",      "Stamina",       "NpcSwingCharge",   0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 3, kToggle, "Zerar custos vanilla",      "Stamina",       "ZeroVanillaCosts", 0, 1, 1, 1, nullptr, nullptr, 0, kActNone });

		// Aba 4: Avancado
		list.push_back({ 4, kChoice, "Modo de stagger",           "Stagger",       "StaggerMode",         0, 1, 1, 0, nullptr, ChoicesStaggerMode(), 2, kActNone });
		list.push_back({ 4, kToggle, "Maxsu/DBH eventos",         "Parry",         "BlockReactEvents",    0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 4, kToggle, "Zerar dano pre-motor",      "Parry",         "NoDamage",            0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 4, kToggle, "Deflect exige parry antes", "Magic",         "DeflectRequireParry", 0, 1, 1, 0, nullptr, nullptr, 0, kActNone });
		list.push_back({ 4, kToggle, "Diagnostico no log",        "Diagnostics",   "Enabled",             0, 1, 1, 1, nullptr, nullptr, 0, kActNone });
		list.push_back({ 4, kAction, "Repor padroes do INI",      "",              "",                    0, 0, 0, 0, nullptr, nullptr, 0, kActReset });

		return list;
	}

	inline std::vector<int> TabItems(int tab)
	{
		std::vector<int> out;
		const std::vector<MenuItem> & all = Items();
		for(size_t i = 0; i < all.size(); i++)
			if(all[i].tab == tab) out.push_back((int)i);
		return out;
	}

	// ------------------------------------------------------------------ State & Geometry
	struct MenuState
	{
		int   tab;
		int   selected;
		int   scroll;
		int   panelX, panelY, panelW, panelH;
		bool  positioned;
		bool  draggingMove;
		bool  draggingResize;
		int   activeSliderIdx; // index into Items(), or -1
		int   dragDX, dragDY;
		int   resizeStartW, resizeStartH, resizeStartX, resizeStartY;
		int   mouseX, mouseY;
		int   screenW, screenH;
		bool  savedFlash;
		char  status[96];
		DWORD statusUntil;
		SHORT polledKeys[256];
		bool  polledLmb;

		// Atlas (16x8 cells of 32x32 -> 512x256, cell 127 = solid white)
		IDirect3DDevice9 *  fontDevice;
		IDirect3DTexture9 * atlas;
		float               advance[128];

		MenuState() :
			tab(0), selected(0), scroll(0),
			panelX(0), panelY(0), panelW(700), panelH(500),
			positioned(false), draggingMove(false), draggingResize(false),
			activeSliderIdx(-1), dragDX(0), dragDY(0),
			resizeStartW(700), resizeStartH(500), resizeStartX(0), resizeStartY(0),
			mouseX(640), mouseY(360), screenW(1280), screenH(720),
			savedFlash(false), statusUntil(0), polledLmb(false),
			fontDevice(nullptr), atlas(nullptr)
		{
			status[0] = 0;
			memset(polledKeys, 0, sizeof(polledKeys));
			for(int i = 0; i < 128; i++) advance[i] = 10.0f;
		}
	};

	inline MenuState & St() { static MenuState s; return s; }

	inline void SetStatus(const char * msg)
	{
		MenuState & st = St();
		strncpy_s(st.status, sizeof(st.status), msg ? msg : "", _TRUNCATE);
		st.statusUntil = GetTickCount() + 2600;
	}

	inline void ToggleMenu()
	{
		const LONG prev = InterlockedCompareExchange(&OpenFlag(), 0, 0);
		const LONG next = prev ? 0 : 1;
		InterlockedExchange(&OpenFlag(), next);
		MenuState & st = St();
		st.draggingMove = false;
		st.draggingResize = false;
		st.activeSliderIdx = -1;
		st.savedFlash = false;
		if(next)
		{
			// Limpa estado anterior das teclas para evitar disparo imediato ao abrir
			for(int i = 0; i < 256; i++) st.polledKeys[i] = GetAsyncKeyState(i);
			st.polledLmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
		}
	}

	inline void CloseMenu()
	{
		MenuState & st = St();
		st.draggingMove = false;
		st.draggingResize = false;
		st.activeSliderIdx = -1;
		InterlockedExchange(&OpenFlag(), 0);
	}

	inline void NotifyChanged()
	{
		if(Cbs().onConfigChanged) Cbs().onConfigChanged();
	}

	inline float ReadValue(const MenuItem & it)
	{
		if(it.kind == kFloat) return ReadIniF(it.sec, it.key, it.defV);
		return (float)ReadIniI(it.sec, it.key, (int)it.defV);
	}

	inline void WriteValue(const MenuItem & it, float v)
	{
		if(it.kind == kAction)
		{
			if(it.action == kActRecover && Cbs().onRecoverGame) { Cbs().onRecoverGame(); SetStatus("Jogo recuperado / estados limpos."); }
			else if(it.action == kActReset && Cbs().onResetDefaults) { Cbs().onResetDefaults(); SetStatus("Padroes do INI repostos."); }
			return;
		}
		if(it.kind == kToggle)
		{
			WriteIniI(it.sec, it.key, v != 0.0f ? 1 : 0);
		}
		else if(it.kind == kFloat)
		{
			if(v < it.minV) v = it.minV;
			if(v > it.maxV) v = it.maxV;
			WriteIniF(it.sec, it.key, v);
		}
		else if(it.kind == kInt || it.kind == kChoice)
		{
			int iv = (int)floorf(v + 0.5f);
			if(iv < (int)it.minV) iv = (int)it.minV;
			if(iv > (int)it.maxV) iv = (int)it.maxV;
			WriteIniI(it.sec, it.key, iv);
			if(it.action == kActProfile && Cbs().onApplyProfile)
			{
				Cbs().onApplyProfile(iv);
				SetStatus("Perfil de dificuldade aplicado.");
				return;
			}
		}
		St().savedFlash = false;
		NotifyChanged();
	}

	inline void StepItem(const MenuItem & it, int dir)
	{
		if(it.kind == kAction)
		{
			WriteValue(it, 0.0f);
			return;
		}
		if(it.kind == kToggle)
		{
			const int cur = ReadIniI(it.sec, it.key, (int)it.defV);
			WriteValue(it, cur ? 0.0f : 1.0f);
			return;
		}
		if(it.kind == kChoice)
		{
			int cur = ReadIniI(it.sec, it.key, (int)it.defV);
			const int step = (dir < 0) ? -1 : 1;
			cur = (cur + step + it.choiceCount) % it.choiceCount;
			WriteValue(it, (float)cur);
			return;
		}
		float cur = ReadValue(it);
		cur += (dir < 0 ? -it.step : it.step);
		WriteValue(it, cur);
	}

	inline void FormatValue(const MenuItem & it, char * out, size_t outSz)
	{
		if(it.kind == kToggle)
		{
			const int v = ReadIniI(it.sec, it.key, (int)it.defV);
			sprintf_s(out, outSz, "%s", v ? "ON" : "OFF");
		}
		else if(it.kind == kFloat)
		{
			const float v = ReadIniF(it.sec, it.key, it.defV);
			if(it.fmt && strstr(it.fmt, "%%")) sprintf_s(out, outSz, it.fmt, v * 100.0f);
			else sprintf_s(out, outSz, it.fmt ? it.fmt : "%.2f", v);
		}
		else if(it.kind == kInt)
		{
			const int v = ReadIniI(it.sec, it.key, (int)it.defV);
			sprintf_s(out, outSz, it.fmt ? it.fmt : "%d", v);
		}
		else if(it.kind == kChoice)
		{
			int v = ReadIniI(it.sec, it.key, (int)it.defV);
			if(v < 0) v = 0;
			if(v >= it.choiceCount) v = it.choiceCount - 1;
			sprintf_s(out, outSz, "%s", it.choices[v]);
		}
		else
		{
			sprintf_s(out, outSz, "Executar");
		}
	}

	// ------------------------------------------------------------------ D3D9 single-atlas renderer
	static const int   kCell   = 32;
	static const int   kCols   = 16;
	static const int   kRows   = 8;
	static const int   kAtlasW = kCell * kCols;
	static const int   kAtlasH = kCell * kRows;
	static const int   kSolid  = 127;
	static const DWORD kFvf    = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

	struct Vert
	{
		float x, y, z, rhw;
		DWORD color;
		float u, v;
	};

	inline std::vector<Vert> & Verts() { static std::vector<Vert> v; return v; }

	inline void AddQuad(float x, float y, float w, float h, DWORD col, float u0, float v0, float u1, float v1)
	{
		std::vector<Vert> & vb = Verts();
		const Vert a = { x,     y,     0.0f, 1.0f, col, u0, v0 };
		const Vert b = { x + w, y,     0.0f, 1.0f, col, u1, v0 };
		const Vert c = { x,     y + h, 0.0f, 1.0f, col, u0, v1 };
		const Vert d = { x + w, y + h, 0.0f, 1.0f, col, u1, v1 };
		vb.push_back(a); vb.push_back(b); vb.push_back(c);
		vb.push_back(b); vb.push_back(d); vb.push_back(c);
	}

	inline void AddTri(float x0, float y0, float x1, float y1, float x2, float y2, DWORD col)
	{
		const float su = ((kSolid % kCols) * kCell + kCell * 0.5f) / (float)kAtlasW;
		const float sv = ((kSolid / kCols) * kCell + kCell * 0.5f) / (float)kAtlasH;
		std::vector<Vert> & vb = Verts();
		vb.push_back({ x0, y0, 0.0f, 1.0f, col, su, sv });
		vb.push_back({ x1, y1, 0.0f, 1.0f, col, su, sv });
		vb.push_back({ x2, y2, 0.0f, 1.0f, col, su, sv });
	}

	inline void AddRect(float x, float y, float w, float h, DWORD col)
	{
		const float su = ((kSolid % kCols) * kCell + kCell * 0.5f) / (float)kAtlasW;
		const float sv = ((kSolid / kCols) * kCell + kCell * 0.5f) / (float)kAtlasH;
		AddQuad(x, y, w, h, col, su, sv, su, sv);
	}

	inline void AddBorder(float x, float y, float w, float h, float t, DWORD col)
	{
		AddRect(x, y, w, t, col);
		AddRect(x, y + h - t, w, t, col);
		AddRect(x, y, t, h, col);
		AddRect(x + w - t, y, t, h, col);
	}

	inline float MeasureText(const char * text, float sizePx)
	{
		if(!text) return 0.0f;
		const MenuState & st = St();
		const float scale = sizePx / 22.0f;
		float w = 0.0f;
		for(const char * p = text; *p; ++p)
		{
			unsigned char ch = (unsigned char)*p;
			if(ch < 32 || ch > 126) ch = '?';
			w += st.advance[ch] * scale;
		}
		return w;
	}

	inline void AddText(float x, float y, DWORD col, const char * text, float sizePx = 15.0f)
	{
		if(!text || !text[0]) return;
		const MenuState & st = St();
		const float scale = sizePx / 22.0f;
		const float chW = (float)kCell * scale;
		const float chH = (float)kCell * scale;
		float cx = x;
		for(const char * p = text; *p; ++p)
		{
			unsigned char ch = (unsigned char)*p;
			if(ch < 32 || ch > 126) ch = '?';
			const int colI = ch % kCols;
			const int rowI = ch / kCols;
			const float u0 = (float)(colI * kCell) / (float)kAtlasW;
			const float v0 = (float)(rowI * kCell) / (float)kAtlasH;
			const float u1 = (float)((colI + 1) * kCell) / (float)kAtlasW;
			const float v1 = (float)((rowI + 1) * kCell) / (float)kAtlasH;
			AddQuad(cx, y, chW, chH, col, u0, v0, u1, v1);
			cx += st.advance[ch] * scale;
		}
	}

	inline void AddCursor(float mx, float my)
	{
		// Seta com contorno escuro + miolo branco
		AddTri(mx, my, mx, my + 19.0f, mx + 13.0f, my + 13.0f, 0xFF000000u);
		AddTri(mx + 1.2f, my + 2.5f, mx + 1.2f, my + 16.5f, mx + 10.6f, my + 12.2f, 0xFFFFFFFFu);
	}

	inline bool BuildAtlas(IDirect3DDevice9 * dev)
	{
		MenuState & st = St();
		if(st.atlas && st.fontDevice == dev) return true;
		if(st.atlas) { st.atlas->Release(); st.atlas = nullptr; }
		st.fontDevice = dev;

		HDC dc = CreateCompatibleDC(nullptr);
		if(!dc) return false;
		BITMAPINFO info;
		memset(&info, 0, sizeof(info));
		info.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
		info.bmiHeader.biWidth       = kAtlasW;
		info.bmiHeader.biHeight      = -kAtlasH;
		info.bmiHeader.biPlanes      = 1;
		info.bmiHeader.biBitCount    = 32;
		info.bmiHeader.biCompression = BI_RGB;

		void * bits = nullptr;
		HBITMAP bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		if(!bmp || !bits) { DeleteDC(dc); return false; }

		HGDIOBJ oldBmp = SelectObject(dc, bmp);
		HFONT font = CreateFontW(-22, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
			OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
		if(!font) font = CreateFontW(-22, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
			OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Arial");
		HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, RGB(255, 255, 255));
		memset(bits, 0, (size_t)kAtlasW * kAtlasH * 4);

		for(int ch = 32; ch <= 126; ++ch)
		{
			const int x = (ch % kCols) * kCell;
			const int y = (ch / kCols) * kCell;
			const wchar_t wc = (wchar_t)ch;
			TextOutW(dc, x + 3, y + 2, &wc, 1);
			SIZE ext = { 10, 22 };
			st.advance[ch] = GetTextExtentPoint32W(dc, &wc, 1, &ext) ? (float)ext.cx : 11.0f;
		}
		GdiFlush();

		// Celula solida branca (kSolid = 127)
		const int sx = (kSolid % kCols) * kCell;
		const int sy = (kSolid / kCols) * kCell;
		for(int y = 0; y < kCell; ++y)
			for(int x = 0; x < kCell; ++x)
				((DWORD *)bits)[(size_t)(sy + y) * kAtlasW + sx + x] = 0x00FFFFFFu;

		IDirect3DTexture9 * tex = nullptr;
		HRESULT hr = dev->CreateTexture(kAtlasW, kAtlasH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
		if(FAILED(hr) || !tex)
			hr = dev->CreateTexture(kAtlasW, kAtlasH, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr);

		bool ok = false;
		if(SUCCEEDED(hr) && tex)
		{
			D3DLOCKED_RECT lock;
			memset(&lock, 0, sizeof(lock));
			if(SUCCEEDED(tex->LockRect(0, &lock, nullptr, 0)))
			{
				const DWORD * src = (const DWORD *)bits;
				for(int y = 0; y < kAtlasH; ++y)
				{
					DWORD * dst = (DWORD *)((BYTE *)lock.pBits + (size_t)y * lock.Pitch);
					for(int x = 0; x < kAtlasW; ++x)
					{
						const DWORD p = src[(size_t)y * kAtlasW + x];
						DWORD a = (p >> 16) & 255, ag = (p >> 8) & 255, ab = p & 255;
						if(ag > a) a = ag;
						if(ab > a) a = ab;
						dst[x] = (a << 24) | 0x00FFFFFFu;
					}
				}
				tex->UnlockRect(0);
				st.atlas = tex;
				ok = true;
			}
			else
			{
				tex->Release();
			}
		}
		else
		{
			char ebuf[96]; sprintf_s(ebuf, "KHA-OS: BuildAtlas CreateTexture failed hr=0x%08X", (unsigned)hr); Log(ebuf);
		}

		if(oldFont) SelectObject(dc, oldFont);
		if(font) DeleteObject(font);
		SelectObject(dc, oldBmp);
		DeleteObject(bmp);
		DeleteDC(dc);
		return ok;
	}

	// ------------------------------------------------------------------ Layout helpers
	inline void ClampPanel(int screenW, int screenH)
	{
		MenuState & st = St();
		if(screenW < 400) screenW = 1280;
		if(screenH < 300) screenH = 720;
		st.screenW = screenW;
		st.screenH = screenH;
		if(st.panelW < 540) st.panelW = 540;
		if(st.panelH < 380) st.panelH = 380;
		if(st.panelW > screenW - 24) st.panelW = screenW - 24;
		if(st.panelH > screenH - 24) st.panelH = screenH - 24;
		if(!st.positioned)
		{
			st.panelX = (screenW - st.panelW) / 2;
			st.panelY = (screenH - st.panelH) / 2;
			st.positioned = true;
		}
		if(st.panelX < 0) st.panelX = 0;
		if(st.panelY < 0) st.panelY = 0;
		if(st.panelX + st.panelW > screenW) st.panelX = screenW - st.panelW;
		if(st.panelY + st.panelH > screenH) st.panelY = screenH - st.panelH;
	}

	inline int VisibleRows()
	{
		const int areaH = St().panelH - 42 - 42 - 52; // header + tabs + footer
		const int r = areaH / 34;
		return (r < 4) ? 4 : r;
	}

	inline void SliderRectForRow(int rx, int rw, int ry, int & sx, int & sw, int & sy, int & sh)
	{
		sw = rw / 3;
		if(sw < 140) sw = 140;
		if(sw > 230) sw = 230;
		sx = rx + rw - sw - 86; // deixa espaco para o texto do valor a direita
		sy = ry + 11;
		sh = 8;
	}

	inline void SetSliderFromMouse(const MenuItem & it, int mx, int sx, int sw)
	{
		if(sw <= 0) return;
		float t = (float)(mx - sx) / (float)sw;
		if(t < 0.0f) t = 0.0f;
		if(t > 1.0f) t = 1.0f;
		float v = it.minV + t * (it.maxV - it.minV);
		if(it.step > 0.0f)
			v = it.minV + floorf((v - it.minV) / it.step + 0.5f) * it.step;
		WriteValue(it, v);
	}

	inline void EnsureSelectionInView(int count)
	{
		MenuState & st = St();
		const int vis = VisibleRows();
		if(count <= 0) { st.selected = 0; st.scroll = 0; return; }
		if(st.selected >= count) st.selected = count - 1;
		if(st.selected < 0) st.selected = 0;
		if(st.selected < st.scroll) st.scroll = st.selected;
		if(st.selected >= st.scroll + vis) st.scroll = st.selected - vis + 1;
		const int maxScr = (count > vis) ? (count - vis) : 0;
		if(st.scroll > maxScr) st.scroll = maxScr;
		if(st.scroll < 0) st.scroll = 0;
	}

	inline void HandleMouseDown(int mx, int my)
	{
		MenuState & st = St();
		const int px = st.panelX, py = st.panelY, pw = st.panelW, ph = st.panelH;

		// Botao [X] no canto superior direito
		if(mx >= px + pw - 40 && mx <= px + pw - 6 && my >= py + 6 && my <= py + 36)
		{
			CloseMenu();
			return;
		}
		// Barra de titulo -> arrastar janela
		if(mx >= px && mx <= px + pw && my >= py && my <= py + 42)
		{
			st.draggingMove = true;
			st.dragDX = mx - px;
			st.dragDY = my - py;
			return;
		}
		// Canto inferior direito -> redimensionar
		if(mx >= px + pw - 22 && mx <= px + pw + 2 && my >= py + ph - 22 && my <= py + ph + 2)
		{
			st.draggingResize = true;
			st.resizeStartW = pw;
			st.resizeStartH = ph;
			st.resizeStartX = mx;
			st.resizeStartY = my;
			return;
		}
		// Abas
		const int tc = TabCount();
		const int tabAreaW = pw - 24;
		const int tabW = tabAreaW / tc;
		if(my >= py + 46 && my <= py + 78 && mx >= px + 12 && mx <= px + pw - 12)
		{
			int ti = (mx - (px + 12)) / tabW;
			if(ti < 0) ti = 0;
			if(ti >= tc) ti = tc - 1;
			st.tab = ti;
			st.selected = 0;
			st.scroll = 0;
			return;
		}
		// Rodape: Repor / Guardar
		if(my >= py + ph - 44 && my <= py + ph - 10)
		{
			if(mx >= px + 16 && mx <= px + 146)
			{
				if(Cbs().onResetDefaults) Cbs().onResetDefaults();
				SetStatus("Padroes do INI repostos.");
				return;
			}
			if(mx >= px + pw - 134 && mx <= px + pw - 16)
			{
				NotifyChanged();
				st.savedFlash = true;
				SetStatus("Definicoes guardadas no INI.");
				return;
			}
		}
		// Linhas da lista
		const std::vector<int> idxs = TabItems(st.tab);
		const int vis = VisibleRows();
		const int rx = px + 16;
		const int rw = pw - 32;
		int ry = py + 88;
		for(int i = 0; i < vis && (st.scroll + i) < (int)idxs.size(); i++)
		{
			const int pos = st.scroll + i;
			const int itemIdx = idxs[pos];
			if(mx >= rx && mx <= rx + rw && my >= ry && my <= ry + 30)
			{
				st.selected = pos;
				const MenuItem & it = Items()[itemIdx];
				if(it.kind == kFloat || it.kind == kInt)
				{
					int sx, sw, sy, sh;
					SliderRectForRow(rx, rw, ry, sx, sw, sy, sh);
					if(mx >= sx - 8 && mx <= sx + sw + 8)
					{
						st.activeSliderIdx = itemIdx;
						SetSliderFromMouse(it, mx, sx, sw);
					}
					else if(mx > sx + sw + 8)
					{
						StepItem(it, 1);
					}
					else
					{
						StepItem(it, -1);
					}
				}
				else if(it.kind == kChoice)
				{
					const int mid = rx + rw - 110;
					StepItem(it, (mx < mid) ? -1 : 1);
				}
				else
				{
					StepItem(it, 0);
				}
				return;
			}
			ry += 34;
		}
	}

	inline void HandleMouseMove(int mx, int my)
	{
		MenuState & st = St();
		st.mouseX = mx;
		st.mouseY = my;

		if(st.draggingMove)
		{
			st.panelX = mx - st.dragDX;
			st.panelY = my - st.dragDY;
			ClampPanel(st.screenW, st.screenH);
		}
		else if(st.draggingResize)
		{
			st.panelW = st.resizeStartW + (mx - st.resizeStartX);
			st.panelH = st.resizeStartH + (my - st.resizeStartY);
			ClampPanel(st.screenW, st.screenH);
		}
		else if(st.activeSliderIdx >= 0)
		{
			const int rx = st.panelX + 16;
			const int rw = st.panelW - 32;
			int sx, sw, sy, sh;
			SliderRectForRow(rx, rw, st.panelY + 88, sx, sw, sy, sh);
			SetSliderFromMouse(Items()[st.activeSliderIdx], mx, sx, sw);
		}
	}

	inline void HandleMouseUp()
	{
		MenuState & st = St();
		st.draggingMove = false;
		st.draggingResize = false;
		st.activeSliderIdx = -1;
	}

	inline void HandleKey(UINT vk)
	{
		MenuState & st = St();
		const std::vector<int> idxs = TabItems(st.tab);
		const int count = (int)idxs.size();
		switch(vk)
		{
			case VK_ESCAPE:
			case VK_TAB:
				CloseMenu();
				return;
			case VK_F5:
				NotifyChanged();
				st.savedFlash = true;
				SetStatus("Definicoes guardadas no INI.");
				return;
			case 'W':
			case VK_UP:
				if(count > 0) st.selected = (st.selected > 0) ? (st.selected - 1) : (count - 1);
				EnsureSelectionInView(count);
				return;
			case 'S':
			case VK_DOWN:
				if(count > 0) st.selected = (st.selected + 1) % count;
				EnsureSelectionInView(count);
				return;
			case 'Q':
				st.tab = (st.tab > 0) ? (st.tab - 1) : (TabCount() - 1);
				st.selected = 0; st.scroll = 0;
				return;
			case 'R':
				st.tab = (st.tab + 1) % TabCount();
				st.selected = 0; st.scroll = 0;
				return;
			case VK_PRIOR:
				st.selected -= 5;
				EnsureSelectionInView(count);
				return;
			case VK_NEXT:
				st.selected += 5;
				EnsureSelectionInView(count);
				return;
			case 'A':
			case VK_LEFT:
				if(count > 0) StepItem(Items()[idxs[st.selected]], -1);
				return;
			case 'D':
			case VK_RIGHT:
				if(count > 0) StepItem(Items()[idxs[st.selected]], 1);
				return;
			case 'E':
			case VK_SPACE:
			case VK_RETURN:
				if(count > 0) StepItem(Items()[idxs[st.selected]], 0);
				return;
		}
	}

	inline void PollInputs(void * hwnd, int width, int height)
	{
		MenuState & st = St();
		// Atualiza posicao real do rato mesmo se KHA-OS nao encaminhar WM_MOUSEMOVE
		if(hwnd)
		{
			POINT pt;
			if(GetCursorPos(&pt) && ScreenToClient((HWND)hwnd, &pt))
			{
				RECT rc;
				if(GetClientRect((HWND)hwnd, &rc) && rc.right > 0 && rc.bottom > 0 && width > 0 && height > 0)
				{
					const int mx = (int)(pt.x * (float)width / (float)rc.right);
					const int my = (int)(pt.y * (float)height / (float)rc.bottom);
					if(mx != st.mouseX || my != st.mouseY)
						HandleMouseMove(mx, my);
				}
			}
		}

		// Polling de clique esquerdo como fallback seguro
		const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
		if(lmbDown && !st.polledLmb)
			HandleMouseDown(st.mouseX, st.mouseY);
		else if(!lmbDown && st.polledLmb)
			HandleMouseUp();
		st.polledLmb = lmbDown;

		// Polling de teclado (borda de subida) para garantir que WASD/Q/R/E/TAB/ESC/F5 funcionem sempre
		static const UINT keys[] = {
			VK_ESCAPE, VK_TAB, VK_F5, 'W', 'S', 'A', 'D', 'Q', 'R', 'E',
			VK_SPACE, VK_RETURN, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_PRIOR, VK_NEXT
		};
		for(size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		{
			const UINT vk = keys[i];
			const SHORT cur = GetAsyncKeyState((int)vk);
			if((cur & 0x8000) && !(st.polledKeys[vk] & 0x8000))
				HandleKey(vk);
			st.polledKeys[vk] = cur;
		}
	}

	inline void RenderFrame(void * hwnd, void * devicePtr, int width, int height)
	{
		if(!IsMenuOpen() || !devicePtr || width < 320 || height < 240) return;

		RefreshTheme();
		ClampPanel(width, height);
		PollInputs(hwnd, width, height);
		if(!IsMenuOpen()) return;

		IDirect3DDevice9 * dev = (IDirect3DDevice9 *)devicePtr;
		if(!BuildAtlas(dev)) return;

		IDirect3DStateBlock9 * sb = nullptr;
		if(FAILED(dev->CreateStateBlock(D3DSBT_ALL, &sb)) || !sb) return;
		sb->Capture();

		MenuState & st = St();
		const Theme & t = Thm();
		Verts().clear();

		const float px = (float)st.panelX;
		const float py = (float)st.panelY;
		const float pw = (float)st.panelW;
		const float ph = (float)st.panelH;

		// Sombra, fundo e borda principal
		AddRect(px + 4, py + 4, pw, ph, 0x66000000u);
		AddRect(px, py, pw, ph, t.bg);
		AddBorder(px, py, pw, ph, 2.0f, t.border);

		// Barra de titulo + botao fechar [X]
		AddRect(px, py, pw, 42.0f, t.header);
		AddText(px + 16.0f, py + 9.0f, t.accent, "NahIDWin", 19.0f);
		AddText(px + 114.0f, py + 12.0f, t.muted, "KHA OS", 14.0f);

		const bool xHover = (st.mouseX >= st.panelX + st.panelW - 40 && st.mouseX <= st.panelX + st.panelW - 6 &&
		                     st.mouseY >= st.panelY + 6 && st.mouseY <= st.panelY + 36);
		AddRect(px + pw - 40.0f, py + 6.0f, 32.0f, 28.0f, xHover ? 0xFFA63A3Au : t.offBg);
		AddText(px + pw - 29.0f, py + 9.0f, 0xFFFFFFFFu, "X", 16.0f);

		// Abas
		const int tc = TabCount();
		const float tabW = (pw - 24.0f) / (float)tc;
		for(int i = 0; i < tc; i++)
		{
			const float tx = px + 12.0f + tabW * i;
			const float ty = py + 46.0f;
			const bool active = (i == st.tab);
			AddRect(tx, ty, tabW - 4.0f, 30.0f, active ? t.tabActive : t.tabBg);
			if(active) AddRect(tx, ty + 27.0f, tabW - 4.0f, 3.0f, t.accent);
			const float tw = MeasureText(TabName(i), 14.0f);
			AddText(tx + (tabW - 4.0f - tw) * 0.5f, ty + 6.0f, active ? 0xFFFFFFFFu : t.muted, TabName(i), 14.0f);
		}

		// Lista de opcoes
		const std::vector<int> idxs = TabItems(st.tab);
		const int count = (int)idxs.size();
		const int vis = VisibleRows();
		EnsureSelectionInView(count);

		const int rxI = st.panelX + 16;
		const int rwI = st.panelW - 32;
		float ry = py + 88.0f;
		for(int i = 0; i < vis && (st.scroll + i) < count; i++)
		{
			const int pos = st.scroll + i;
			const int itemIdx = idxs[pos];
			const MenuItem & it = Items()[itemIdx];
			const bool hovered = (st.mouseX >= rxI && st.mouseX <= rxI + rwI &&
			                      st.mouseY >= (int)ry && st.mouseY <= (int)ry + 30);
			const bool sel = (pos == st.selected) || hovered;
			AddRect((float)rxI, ry, (float)rwI, 30.0f, sel ? t.rowSel : t.row);
			if(pos == st.selected) AddRect((float)rxI, ry, 3.0f, 30.0f, t.accent);
			AddText((float)rxI + 12.0f, ry + 6.0f, sel ? 0xFFFFFFFFu : t.text, it.label, 14.0f);

			char vbuf[64] = { 0 };
			FormatValue(it, vbuf, sizeof(vbuf));

			if(it.kind == kToggle)
			{
				const bool isOn = ReadIniI(it.sec, it.key, (int)it.defV) != 0;
				const float bw = 74.0f;
				const float bx = (float)(rxI + rwI) - bw - 8.0f;
				AddRect(bx, ry + 4.0f, bw, 22.0f, isOn ? t.onBg : t.offBg);
				AddBorder(bx, ry + 4.0f, bw, 22.0f, 1.0f, isOn ? 0xFF56B87Au : 0xFFC45B5Bu);
				const float tw = MeasureText(isOn ? "ON" : "OFF", 13.0f);
				AddText(bx + (bw - tw) * 0.5f, ry + 6.0f, 0xFFFFFFFFu, isOn ? "ON" : "OFF", 13.0f);
			}
			else if(it.kind == kFloat || it.kind == kInt)
			{
				int sx, sw, sy, sh;
				SliderRectForRow(rxI, rwI, (int)ry, sx, sw, sy, sh);
				const float cur = ReadValue(it);
				float frac = (it.maxV > it.minV) ? (cur - it.minV) / (it.maxV - it.minV) : 0.0f;
				if(frac < 0.0f) frac = 0.0f;
				if(frac > 1.0f) frac = 1.0f;
				AddRect((float)sx, (float)sy, (float)sw, (float)sh, t.track);
				AddRect((float)sx, (float)sy, (float)sw * frac, (float)sh, t.accent);
				const float kx = (float)sx + (float)sw * frac - 5.0f;
				AddRect(kx, (float)sy - 5.0f, 10.0f, (float)sh + 10.0f, 0xFFFFFFFFu);
				AddText((float)(sx + sw + 10), ry + 6.0f, t.accent, vbuf, 14.0f);
			}
			else if(it.kind == kChoice)
			{
				const float bw = 180.0f;
				const float bx = (float)(rxI + rwI) - bw - 8.0f;
				AddRect(bx, ry + 4.0f, bw, 22.0f, t.btn);
				AddBorder(bx, ry + 4.0f, bw, 22.0f, 1.0f, t.border);
				char cbuf[80]; sprintf_s(cbuf, "<  %s  >", vbuf);
				const float tw = MeasureText(cbuf, 13.0f);
				AddText(bx + (bw - tw) * 0.5f, ry + 6.0f, 0xFFFFFFFFu, cbuf, 13.0f);
			}
			else
			{
				const float bw = 110.0f;
				const float bx = (float)(rxI + rwI) - bw - 8.0f;
				AddRect(bx, ry + 4.0f, bw, 22.0f, t.btnHover);
				const float tw = MeasureText(vbuf, 13.0f);
				AddText(bx + (bw - tw) * 0.5f, ry + 6.0f, 0xFFFFFFFFu, vbuf, 13.0f);
			}
			ry += 34.0f;
		}

		// Indicador de scroll (se houver mais itens)
		if(count > vis)
		{
			const float sbX = px + pw - 10.0f;
			const float sbY = py + 88.0f;
			const float sbH = (float)vis * 34.0f - 4.0f;
			AddRect(sbX, sbY, 4.0f, sbH, t.track);
			const float thumbH = sbH * ((float)vis / (float)count);
			const float thumbY = sbY + (sbH - thumbH) * ((float)st.scroll / (float)(count - vis));
			AddRect(sbX, thumbY, 4.0f, thumbH, t.accent);
		}

		// Rodape com Repor, Status e Guardar
		AddRect(px, py + ph - 48.0f, pw, 48.0f, t.header);
		AddRect(px + 16.0f, py + ph - 40.0f, 126.0f, 30.0f, t.btn);
		AddText(px + 34.0f, py + ph - 34.0f, t.text, "Repor INI", 14.0f);

		AddRect(px + pw - 134.0f, py + ph - 40.0f, 118.0f, 30.0f, t.onBg);
		AddText(px + pw - 107.0f, py + ph - 34.0f, 0xFFFFFFFFu, st.savedFlash ? "Guardado!" : "Guardar", 14.0f);

		if(st.status[0] && GetTickCount() < st.statusUntil)
		{
			AddText(px + 158.0f, py + ph - 34.0f, 0xFF8FD18Fu, st.status, 13.0f);
		}
		else
		{
			AddText(px + 158.0f, py + ph - 34.0f, t.muted, "WASD / Rato  |  Q/R: Abas  |  F5: Guardar  |  Esc/Tab: Fechar", 12.0f);
		}

		// Grip de redimensionamento no canto inferior direito
		AddTri(px + pw - 16.0f, py + ph - 2.0f, px + pw - 2.0f, py + ph - 2.0f, px + pw - 2.0f, py + ph - 16.0f, t.accent);

		// Cursor proprio sempre por cima
		AddCursor((float)st.mouseX, (float)st.mouseY);

		// Render em unico lote D3D9 dentro de BeginScene/EndScene
		const HRESULT hrBegin = dev->BeginScene();
		const bool began = SUCCEEDED(hrBegin);

		D3DVIEWPORT9 vp = { 0, 0, (DWORD)width, (DWORD)height, 0.0f, 1.0f };
		dev->SetViewport(&vp);
		dev->SetVertexDeclaration(nullptr);
		dev->SetVertexShader(nullptr);
		dev->SetPixelShader(nullptr);
		dev->SetFVF(kFvf);
		dev->SetTexture(0, st.atlas);
		dev->SetTexture(1, nullptr);
		dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
		dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
		dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
		dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
		dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
		dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
		dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
		dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
		dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
		dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
		dev->SetRenderState(D3DRS_ZENABLE, FALSE);
		dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
		dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
		dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
		dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
		dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
		dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
		dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
		dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
		dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
		dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
		dev->SetRenderState(D3DRS_LIGHTING, FALSE);
		dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
		dev->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
		dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
		dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
		dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

		if(!Verts().empty())
			dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(Verts().size() / 3), Verts().data(), sizeof(Vert));

		if(began) dev->EndScene();
		sb->Apply();
		sb->Release();
	}

	inline bool ProcessWndProc(void * hwnd, unsigned int msg, uintptr_t wParam, intptr_t lParam)
	{
		if(!IsMenuOpen()) return false;
		MenuState & st = St();

		// Rato
		if(msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST)
		{
			if(msg == WM_MOUSEWHEEL)
			{
				const short delta = HIWORD(wParam);
				const std::vector<int> idxs = TabItems(st.tab);
				if(delta > 0 && st.selected > 0) st.selected--;
				else if(delta < 0 && st.selected < (int)idxs.size() - 1) st.selected++;
				EnsureSelectionInView((int)idxs.size());
				return true;
			}
			int mx = (int)(short)(lParam & 0xFFFF);
			int my = (int)(short)((lParam >> 16) & 0xFFFF);
			if(hwnd)
			{
				RECT rc;
				if(GetClientRect((HWND)hwnd, &rc) && rc.right > 0 && rc.bottom > 0 && st.screenW > 0 && st.screenH > 0)
				{
					mx = (int)(mx * (float)st.screenW / (float)rc.right);
					my = (int)(my * (float)st.screenH / (float)rc.bottom);
				}
			}
			if(msg == WM_MOUSEMOVE) HandleMouseMove(mx, my);
			else if(msg == WM_LBUTTONDOWN) HandleMouseDown(mx, my);
			else if(msg == WM_LBUTTONUP) HandleMouseUp();
			return true;
		}

		// Teclado: consome tudo enquanto o menu esta aberto para nao afetar o jogo
		if(msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR)
		{
			if(msg == WM_KEYDOWN)
			{
				const UINT vk = (UINT)wParam;
				// Evita disparo duplo quando PollInputs ja captou esta tecla
				if(!(st.polledKeys[vk] & 0x8000))
					HandleKey(vk);
				st.polledKeys[vk] = (SHORT)0x8000;
			}
			return true;
		}
		return false;
	}
}
