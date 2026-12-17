// NAH-I-D-WIN (NahIDWin) - Poise + Postura para Skyrim LE 1.9.32.0 + SKSE 1.7.3.
//
// Cada ator tem DUAS barras, ambas separadas da stamina:
//   POISE   (rapida)  - cada golpe tira poise. Sem quebrar: stagger leve (golpe normal) ou medio (golpe
//                       forte). Quebrou: stagger pesado e o poise volta a encher.
//   POSTURA (lenta, estilo Sekiro) - cada golpe enche a postura; ela baixa sozinha com o tempo.
//                       Quando enche por completo: BLEEDOUT (ajoelhado, indefeso durante alguns segundos).
// Golpes bloqueados enchem as duas barras so um pouco e nao dao stagger.
// Nao ha nenhum script em ciclo.
//
// Como se provoca o stagger (StaggerMode no .ini):
//   0 = (por omissao) o plugin envia UM evento de mod ("NahIDWin_Stagger") por stagger; um script
//       Papyrus minimo (NahIDWinBridge) recebe-o e lanca um feitico de stagger do proprio jogo.
//   1 = (experimental, diagnostico) o plugin tenta tocar a animacao de stagger sozinho, sem Papyrus.
//       Pode falhar ou fechar o jogo: serve para descobrirmos o caminho mais leve. Use um save de teste.
//
// O diagnostico (secao [Diagnostics]) regista tudo no log: golpes, contas do poise, eventos enviados,
// confirmacoes do script (e o atraso), e despeja os primeiros bytes das funcoes do jogo que precisamos
// de identificar para a versao sem Papyrus.
//
// v0.7.0 (base: projeto corrigido pelo utilizador): parry = janela de imunidade total decidida so pelo tempo (sem esperar pela marca de "bloqueado").
//   - Dano de vida (hook em Actor::HandleHealthDamage, assinatura verificada): parry = dano zero, furia = reducao,
//     BleedOut = bonus de dano. Dificuldade propria por GMST (fDiffMult*), sem contas de devolucao de vida.
//   - Parry: tecla de bloqueio lida na DLL (receptor de input), janela configuravel.
//   - Furia: tecla G, imunidade a stagger, reducao de dano, sem custo de estamina durante a furia.
//   - Barras: TrueHUD = Postura; linhas proprias de Poise e Furia no jogador e (experimental) por baixo dos inimigos.
// O Papyrus fica so com o stagger (feiticos), BleedOut, FX do parry e exaustao.
//
// Licenca GPL-3.0. A base de compilacao e os enderecos vem do FreeClimb LE / SoftTarget LE (GPL-3.0).

#include "skse/PluginAPI.h"
#include "skse/skse_version.h"
#include "skse/GameRTTI.h"
#include "skse/GameForms.h"
#include "skse/GameData.h"
#include "skse/GameObjects.h"
#include "skse/GameReferences.h"
#include "skse/GameExtraData.h"
#include "skse/GameEvents.h"
#include "skse/GameMenus.h"
#include "skse/GameInput.h"
#include "skse/GameSettings.h"
#include "skse/NiTypes.h"
#include "skse/NiObjects.h"
#include "skse/PapyrusVM.h"
#include "skse/PapyrusNativeFunctions.h"
#include "Log.h"
#include "Engine.h"
#include "ParryCore.h"
#include "KhaosHost.h"

#include <shlobj.h>
#include <ctype.h>
#include <math.h>
#include <map>
#include <vector>
#include <string>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <map>
#include <set>
#include <functional>

#define PLUGIN_NAME			"NahIDWin"
#define PLUGIN_VERSION_STR	"0.46.0 (KHA OS interactive menu, Player/NPC diff 1-500%, Stamina tab)"
#define PLUGIN_LOG_FILE		"\\My Games\\Skyrim\\SKSE\\NahIDWin.log"

static PluginHandle				g_pluginHandle	= kPluginHandle_Invalid;
static SKSEMessagingInterface *	g_messaging		= NULL;
static SKSEPapyrusInterface *	g_papyrus		= NULL;

// O SKSE declara estas funcoes mas so as define em ficheiros que nao compilamos.
// Definimos aqui com os enderecos da LE 1.9.32.0 (confirmados no FreeClimb LE / TrueHUD LE).
const _LookupREFRByHandle LookupREFRByHandle = (_LookupREFRByHandle)0x004A9180;
const _CreateRefHandleByREFR CreateRefHandleByREFR = (_CreateRefHandleByREFR)0x0065CC00;
const _LookupFormByID LookupFormByID = (_LookupFormByID)0x00451A30;
// Evento de golpe do jogo (endereco do SKSE 1.7.3, GameEvents.cpp).
EventDispatcher<TESHitEvent> * g_hitEventDispatcher = (EventDispatcher<TESHitEvent> *)0x012E4F60;

// ---------------------------------------------------------------------------------------------
// Estrutura do evento de mod do SKSE (copia do SKSEModCallbackEvent do SKSE 1.7.3).
struct PoiseModEvent
{
	BSFixedString	eventName;
	BSFixedString	strArg;
	float			numArg;
	TESForm *		sender;

	PoiseModEvent(const char * a_eventName, const char * a_strArg, float a_numArg, TESForm * a_sender) :
		eventName(a_eventName), strArg(a_strArg), numArg(a_numArg), sender(a_sender) {}
};

// ---------------------------------------------------------------------------------------------
// Interface (parcial) da API do TrueHUD LE, versao 1. So as funcoes ate RegisterSpecialResourceFunctions,
// na MESMA ordem do TrueHUDAPI.h (a ordem e o que importa). Nunca derivamos desta classe.
namespace THUD
{
	typedef UInt32 ActorHandle;
	typedef UInt32 ActorValueId;
	enum APIResult : unsigned char { kOK = 0, kNotOwner, kMustKeep, kAlreadyGiven, kAlreadyTaken, kWidgetFailedToLoad, kBadThread };
	typedef std::function<float(Actor *)> SpecialResourceCallback;

	class IVTrueHUD1
	{
	public:
		virtual unsigned long GetTrueHUDThreadId() const noexcept = 0;
		virtual APIResult RequestTargetControl(PluginHandle a_handle) noexcept = 0;
		virtual APIResult RequestSpecialResourceBarsControl(PluginHandle a_handle) noexcept = 0;
		virtual APIResult SetTarget(PluginHandle a_handle, ActorHandle a_actor) noexcept = 0;
		virtual APIResult SetSoftTarget(PluginHandle a_handle, ActorHandle a_actor) noexcept = 0;
		virtual void AddActorInfoBar(ActorHandle a_actor) noexcept = 0;
		virtual void RemoveActorInfoBar(ActorHandle a_actor, unsigned char a_mode) noexcept = 0;
		virtual void AddBoss(ActorHandle a_actor) noexcept = 0;
		virtual void RemoveBoss(ActorHandle a_actor, unsigned char a_mode) noexcept = 0;
		virtual void FlashActorValue(ActorHandle a_actor, ActorValueId a_av, bool a_long) noexcept = 0;
		virtual APIResult FlashActorSpecialBar(PluginHandle a_handle, ActorHandle a_actor, bool a_long) noexcept = 0;
		virtual APIResult RegisterSpecialResourceFunctions(PluginHandle a_handle, SpecialResourceCallback && a_cur, SpecialResourceCallback && a_max, bool a_specialMode, bool a_displayForPlayer) noexcept = 0;
	};
}

namespace
{
	// ------------------------------------------------------------------ afinacoes (.ini)
	struct Config
	{
		int		enabled;			// 1 = ligado
		int		applyPlayer;		// 1 = o jogador tem poise
		int		applyNPCs;			// 1 = os outros atores tem poise
		int		staggerMode;		// 0 = mini-script Papyrus, 1 = nativo (experimental)
		int		nativeSlot;			// modo 1: posicao da funcao NotifyAnimationGraph na tabela do IAnimationGraphManagerHolder
		char	nativeEvent[48];	// modo 1: nome do evento de animacao

		// poise maximo = massa da raca * massMult + armadura * armorFrac (minimo minPoise)
		float	massMult;
		float	armorFrac;
		float	minPoise;
		int		armorAV;			// valor de ator da armadura (39 = DamageResist)

		// dano de poise por golpe
		float	weightMult;			// peso da arma * isto
		float	attackerMassMult;	// massa de quem bate * isto
		float	typeBase[10];		// base por tipo de arma (0 = punhos ... 9 = besta)
		float	unarmedMult;		// dano fisico da raca * isto (punhos e criaturas)
		float	creatureBase;		// base para ataques sem arma (criaturas)
		float	magicDamage;		// dano fixo de feiticos
		float	staggerStatMult;	// o valor "stagger" da arma multiplica o dano por (1 + stagger * isto)
		float	powerMult;			// ataque forte
		float	bashMult;			// golpe de escudo
		float	blockedMult;		// golpe bloqueado
		float	sneakMult;			// ataque furtivo
		float	rangedMult;			// projeteis (flechas)
		float	playerTakenMult;	// o jogador leva isto vezes mais dano de poise

		// regeneracao e quebra
		float	regenSeconds;		// tempo para encher de 0 a cheio
		float	regenDelay;			// segundos sem levar golpe antes de comecar a regenerar
		float	resetFraction;		// poise depois do stagger (1.0 = cheio)
		float	immuneSeconds;		// depois do stagger, o poise nao desce durante este tempo
		float	behindDir;			// v0.29.4: staggerDirection enviado quando o golpe vem de tras (Maxsu/SLB: faixa 0.25-0.5 = cai para a frente)

		// poise: ajustes de dificuldade
		float	poiseMaxScalePlayer;	// o poise maximo do jogador e multiplicado por isto
		float	poiseMaxScaleNpc;		// idem para os outros
		float	npcTakenMult;			// os outros levam isto vezes mais dano de poise e de postura

		// stagger leve / medio
		int		lightEnabled;
		int		lightPlayer;
		int		lightNpc;
		int		lightCooldownMs;	// tempo minimo entre dois staggers leves no mesmo ator
		// v0.22: classes de ataque/defesa 1-4, escaloes de poise, staggerlock
		float	classDiffBase, classPostureFloor, classPoiseStep, armorClassMid, armorClassHeavy;
		float	lightWeightMax, midWeightMax, creatureHeavyMass, creatureMidMass;
		float	tierMid, tierLow, postureTierHigh, postureTierMid, postureTierLow;
		float	lockSecondsNpc, lockSecondsPlayer, lockPostureMult, severePostureMult;
		int		magicClass;
		int		attackRecoverMs;
		// v0.23 estamina
		int		newCost, npcSwingCharge, zeroVanilla, classRegen;
		float	swingBase, swingPerWeight, powerMult2, bashMult2, blockStamFactor, blockStamShield, guardBreakPosture;
		float	lowStamZone, lowStamRegen, lowStamPoise, poiseRegenMid, poiseRegenLow, classRegenPenalty;
		float	exhaustMaxSeconds, exhaustTargetPct, exhaustRegenFactor, npcSwingRange, exhRecoverStam;
		float	npcBlockedMult, npcPostureBlockedMult, npcSwingPct, npcBlockPct;
		float	levelPoise, atkLevelDmg, playerStaggerFloor, creatureDmgMult, giantDmgMult, exhaustBlockMult;
		int		exhaustBlockActions, exhaustBlockInput, behavior, model, noFallMax;
		float	exhAtkDmgMult, exhAtkPoiseMult, selfPoiseLight, selfPoiseHeavy, brokenSeconds, brokenDmgMult;
		int		legacyStagger;
		int		suppressVanilla, npcGuardRules, staggerGuardMs, npcBlockDelayMs, lockRepeatMs, lockRetryMs, lockMaxRetries;
		float	wornWeightMid, wornWeightHeavy;
		float	wornScoreMid, wornScoreHeavy; int wornMode, hitchMs; int animTier[6]; int exhaustAnim; int perfMode, tickMs; int statCache, tableCache, nativeEquip, nativeSwing;
		int bigAtkNormal, bigAtkPower;			// v0.29.0: classe do ataque de gigantes
		float bigPoiseRegen, bigPostureRegen;	// v0.29.0: velocidade de regeneracao do poise/postura dos grandes
		float classRegenCombat[4];				// v0.29.0: regeneracao em combate (%) por classe de armadura 1-3 (0 = usar CombatRegenPercent)
		int dbgNoHealth, dbgNoNotify, dbgNoBlockStam, dbgNoParry;
		// deflect continuo
		int		deflectRequireParry, deflectRecast;
		float	deflectCostWeapon, deflectCostShield, deflectRetWeapon, deflectRetShield, deflectPoiseFactor, deflectPostureFactor, deflectWindowMs;
		int		lightCooldownPlayerMs;	// idem, para o jogador
		int		mediumOnPower;		// golpe forte (power attack) sem quebrar da stagger medio

		// postura
		int		postureEnabled;
		float	postureBase;			// postura maxima = base + vidaMax*frac + armadura*frac
		float	postureHealthFrac;
		float	postureArmorFrac;
		float	postureDifficulty;		// 1.0 normal; maior = a postura quebra com mais dificuldade
		float	postureDamageMult;		// dano de postura = dano de poise (sem bloqueio) * isto
		float	postureBlockedMult;		// golpe bloqueado: dano de postura * isto
		float	postureRegenSeconds;	// tempo para baixar de cheia a zero
		float	postureRegenDelay;
		float	postureResetFraction;	// postura depois do BleedOut (0 = vazia)
		float	postureLowHealthBonus;	// com vida baixa a postura enche mais depressa (1.0 = ate 2x com a vida a 0)
		float	postureScalePlayer;		// a postura maxima do jogador * isto
		float	postureScaleNpc;
		float	bleedSeconds;			// duracao do BleedOut
		float	bleedExtraImmune;		// segundos de imunidade depois de levantar

		// estamina: custo de bater (separado do poise)
		int		stamEnabled;
		float	swingCostPlayer;		// por balanco de arma do jogador (feito pelo script ponte, evento de animacao)
		float	hitCostNpc;				// por golpe de NPC/criatura (feito na DLL)
		float	typeMult[13];			// custo por tipo de arma (codigos do Papyrus: 0 punhos, 1 espada, 2 adaga, 3 machado, 4 maca, 5 espada 2m, 6 machado/martelo 2m, 7 arco, 8 cajado, 9 feitico, 10 escudo, 11 tocha, 12 besta)
		float	powerCostMult;			// golpe forte
		float	bashCostMult;			// golpe de escudo
		float	armorCostFactor;		// custo * (1 + armadura/100 * isto)
		int		armorRegenEnabled;		// armadura abranda a regeneracao de estamina do jogador
		float	armorRegenFactor;		// regeneracao % = 100 / (1 + armadura/100 * isto)

		// exaustao: estamina a zero
		int		exhaustEnabled;
		float	exhaustSeconds;			// tempo sem poder atacar nem regenerar
		float	exhaustCooldown;
		float	exhStopSec; int exhReenter;		// minimo entre duas exaustoes
		int		exhaustNpc;				// NPCs tambem (levam stagger pesado)
		float	exhaustDmgMult;			// poise e postura: dano a mais enquanto exausto (jogador e NPC)
		float	npcExhaustSeconds;		// duracao da exaustao de um NPC (so para o dano a mais)
		float	npcStamFloorPct;		// NPC: o nosso dreno de estamina nao desce abaixo disto (% do maximo); ao chegar la = exaustao
		float	npcExhaustRecoverPct;	// NPC: estamina (% do maximo) que recupera ao entrar em exaustao
		int		regenEnabled;			// regeneracao em combate (jogador)
		float	regenCombatPct;			// % da regeneracao normal em combate
		int		regenDelayMs;			// sem regenerar durante este tempo depois de um golpe
		float	regenBlockFactor;		// multiplicador enquanto segura o bloqueio
		float	stCombatGmst, stDelayMax, stDamagedDelay;	// v0.29.12: Game Settings de regeneracao aplicados pela DLL
		int		stOwnRegen, stZeroCosts;

		// empurrao no stagger pesado (so em condicoes especificas)
		float	giantMass;				// massa da raca a partir da qual e gigante

		// avisos e golpes proprios
		// parry proprio (janela depois de levantar o bloqueio)
		int		nativeSound;			// v0.26.4: the DLL plays the parry/block sound itself (LE 1.9.32 audio functions, see PlaySoundAt)
		int		blockSound;				// 1 = also on a normal block (Mode 0)
		int		blockReact;				// v0.26.3: Mode 0 (DLL) - on a blocked hit the DLL sends the block-hit animation events to the player
		int		blockReactStopMs;		// delay before the end event
		char	blockHitEvent[48];
		char	blockHitStopEvent[48];
		int		logPlayerDamage;		// diagnostico: regista cada dano de vida que o jogador leva (para achar "dano a duplicar")
		float	powerOwnCost;			// custo proprio do golpe forte (0 = so o do jogo, fPowerAttackStaminaPenalty)
		int		parryEnabled;
		int		parryWindowMs;
		float	parryAttackerPosture;	// fracao da postura maxima do atacante que enche
		int		parryAttackerStagger;	// 1 = o atacante leva stagger medio
		float	parryDefPostureRecover;	// fracao da postura maxima que o defensor recupera
		float	parryDefPoiseRecover;	// fracao do poise maximo que o defensor recupera
		int		parryFx;				// faiscas e som (usa os do Inpa Sekiro se instalado)
		int		parryNoDamage;			// 1 = o golpe aparado nao causa dano de vida (intercetado na funcao de dano do motor)
		int		parryRequireHeld;		// 1 = a janela acaba quando largas o bloqueio
		int		parryCapMs;				// window after a player parry in which stamina is capped at before+refund (0 = off)
		float	parryDefStaminaRecover;	// fracao da estamina maxima que o defensor recupera
		float	parryAttackerStamina;	// estamina que o atacante perde
		int		parryFrontAngle;		// graus de cada lado em que o golpe conta
		int		blockDrain;				// 1 = bloqueio normal gasta estamina do atacante
		float	blockDrainBase;
		float	blockDrainPower;
		int		parryCooldownMs;		// minimo entre duas janelas de parry (evita carregar sem parar)
		int		parryPerfectMs;		// Fase 1: sub-janela inicial de parry perfeito (ms)
		int		parryNpcEnabled;		// Fase 1: 0 = apenas jogador; 1 = pronto para NPCs na Fase 2
		int		parryCheckUnblockable;	// Fase 1: 1 = respeita isUnblockableHit no atacante

		// furia: imunidade temporaria em troca de vida ou estamina
		// vidas extra do jogador
		int		livesEnabled, livesLevel2, livesLevel3;
		float	livesHealthPct, livesGoldPct, livesInvuln;
		// bosses (2 vidas): unico + nivel minimo
		int		execEnabled, execBigKill, execMeleeOnly;
		float	execRange, execChance, execPowerChance;
		float	lockProtectNpc, lockProtectPlayer;	// v0.29.1
		float	creatureSwingPct, creaturePowerPct;						// v0.29.2
		float	npcPowerMult, npcBashMult, creatureBashPct;
		int		creatureRegenPauseMs;								// v0.29.19
		float	creatureRegenPct;									// v0.30.0: depois da pausa regenera so isto (% da estamina maxima por segundo)
		int		momEnabled, momNpc, momWindowMs, momLevels;
		float	momDecay, momVariety;	// v0.34.0
		float	momCapPlayer, momCapNpc, momPowerInc, momBashInc, momPoiseLoss;
		int		execLethalAt, fatalFlag;	// v0.29.10
		int		combatGate;	float combatHold;	// v0.33.0: fora de combate a DLL desliga o que so serve em combate
		int		execMode, npcScanMs, kokusenAnim, execLethal, inpaVanilla;								// v0.29.1
		int		execKey;			// v0.31.0: 1 = a tecla Ativar (E) executa o alvo com a postura quebrada
		float	execKeyRange;		// v0.31.0: alcance (unidades do jogo) da tecla de execucao
		float	gbDmgMult, lockPostureCapPct;
		// v0.29.16: poise por classe/raca, reducao de dano pelo poise, poise quebrado preso (hold)
		float	classPoiseMult[4], orcPoiseMult;
		int		redEnabled;
		float	redClass[4], redNpc, redPlayer;
		int		holdEnabled, holdPlayer, holdRepeatMs, blockResend;
		int		holdStyle, holdMarkExec, playerPostureBleed;	// v0.29.17: 0 stun (stagger do tamanho da arma + imobilizado), 1 bleedout; marca de execucao; reacao do jogador
		float	holdHeavySeconds;			// execucao garantida (evento para o Papyrus); gigantes/dragoes: matar
		float	bossPoiseMult, bossPostureMult, bigPoiseMult, bigPostureMult;
		float	clsPoise[8], clsPosture[8], clsAtk[8];	// v0.32.0: classe do ator (0 humanoide, 1 morto-vivo, 2 animal pequeno, 3 animal, 4 gigante/troll, 5 dragao, 6 constructo, 7 daedra/espirito)
		int		momAll;
		float	momDmgPct;
		int		livesEssential;	// 1 = metodo do SkyTweak: jogador essencial enquanto ha vidas (bleedout verdadeiro do jogo)
		int		bossEnabled, bossLevelMargin;
		int		magicDotMs, deflectEnabled;
		int		diffManagePlayer, diffManageNpc;
		int		diffPlayerPct, diffNpcPct;
		int		perilEnabled, perilChance, perilWindowMs;
		float	perilCooldown, perilDmgMult, perilParryPosture, perilRange;
		float	magicDotMult;
		float	bossHealthPct, bossInvuln;
		int		bossLevelRule;

		int		language;				// 0 = ingles, 1 = portugues (texto do MCM e avisos)

		// vida (estilo Sekiro): o dano de vida nao depende da dificuldade do jogo
		int		healthEnabled;
		float	resMaxRes, resMaxArmor, resShield, resWeapon, resBlockMax;	// v0.29.9: [Resist] aplicados pela DLL aos game settings (-1 = nao mexer)
		float	healthTaken;			// o jogador leva isto vezes o dano base (em todas as dificuldades)
		float	healthDealt;			// o jogador causa isto vezes o dano base
		float	bleedDamageMult;		// dano extra que um alvo em BleedOut leva (1.0 = igual)

		float	poiseWarnFraction;		// a barra pisca quando o poise desce abaixo disto (0 = desligado)
		int		ignoreOwnSpells;		// 1 = nao contar os feiticos de stagger deste mod como dano
		// TrueHUD
		int		trueHudMode;		// 0 = desativado, 1 = postura, 2 = poise
		int		hudFlash;			// piscar a barra quando algo quebra

		// diagnostico
		int		diag;				// 1 = diagnostico ligado
		int		logHitsMax;			// quantos golpes escrever no log por sessao (0 = nenhum)
		int		summarySec;			// de quantos em quantos segundos escrever o resumo (0 = nunca)
		int		dumpVtable;			// 1 = despejar a tabela de funcoes de animacao do jogador
		int		logPlayerEvents;	// 1 = registar tudo o que faz o jogador cair ou cambalear
	};
	Config g_cfg;

	char g_iniPath[MAX_PATH] = "";
	char g_menuIniPath[MAX_PATH] = "";	// estado do menu (separado da configuracao): NahIDWin_menu.ini
	FILETIME g_iniTime = { 0, 0 };
	DWORD g_lastReloadCheck = 0;

	void ResolveIniPath()
	{
		HMODULE hm = NULL;
		if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
							   (LPCSTR)&ResolveIniPath, &hm) || !hm)
		{
			strcpy_s(g_iniPath, sizeof(g_iniPath), "Data\\SKSE\\Plugins\\NahIDWin.ini");
			return;
		}
		GetModuleFileNameA(hm, g_iniPath, MAX_PATH);
		char * dot = strrchr(g_iniPath, '.');
		if(dot) strcpy_s(dot, (size_t)(g_iniPath + MAX_PATH - dot), ".ini");
		else strcat_s(g_iniPath, sizeof(g_iniPath), ".ini");
		strcpy_s(g_menuIniPath, sizeof(g_menuIniPath), g_iniPath);
		char * md = strrchr(g_menuIniPath, '.');
		if(md) strcpy_s(md, (size_t)(g_menuIniPath + MAX_PATH - md), "_menu.ini");
	}

	// As secoes do estado do menu (Menu, MenuOpen, Manual) vivem noutro ficheiro: gravar o estado do menu nunca altera nem recarrega a configuracao.
	const char * IniFileFor(const char * section)
	{
		if(g_menuIniPath[0] && section && (_stricmp(section, "Menu") == 0 || _stricmp(section, "MenuOpen") == 0 || _stricmp(section, "Manual") == 0)) return g_menuIniPath;
		return g_iniPath;
	}

	float IniF(const char * section, const char * key, float def)
	{
		char buf[64];
		GetPrivateProfileStringA(section, key, "", buf, sizeof(buf), g_iniPath);
		return buf[0] ? (float)atof(buf) : def;
	}

	int IniI(const char * section, const char * key, int def)
	{
		char buf[64];
		GetPrivateProfileStringA(section, key, "", buf, sizeof(buf), g_iniPath);
		return buf[0] ? atoi(buf) : def;
	}

	// v0.26.2: leitura do .ini com cache (o MCM le centenas de chaves; antes cada uma ia ao disco) e gravacao sem recarregar a cada chave.
	struct IniEntry { bool has; float v; };
	std::map<std::string, IniEntry> g_iniCache;
	volatile LONG g_iniSpin = 0;
	void IniCacheLock() { while(InterlockedCompareExchange(&g_iniSpin, 1, 0) != 0) Sleep(0); }
	void IniCacheUnlock() { InterlockedExchange(&g_iniSpin, 0); }
	std::string IniCacheKey(const char * section, const char * key)
	{
		std::string k = std::string(section) + "|" + key;
		for(size_t i = 0; i < k.size(); i++) k[i] = (char)tolower((unsigned char)k[i]);
		return k;
	}
	void IniCacheClear() { IniCacheLock(); g_iniCache.clear(); IniCacheUnlock(); }
	// Devolve true se a chave existe no .ini (e o valor em *out)
	bool IniCacheGet(const char * section, const char * key, float * out)
	{
		const std::string k = IniCacheKey(section, key);
		IniCacheLock();
		std::map<std::string, IniEntry>::iterator it = g_iniCache.find(k);
		const bool found = (it != g_iniCache.end());
		IniEntry e = { false, 0.0f };
		if(found) e = it->second;
		IniCacheUnlock();
		if(!found)
		{
			char buf[64];
			GetPrivateProfileStringA(section, key, "", buf, sizeof(buf), IniFileFor(section));
			e.has = buf[0] != 0;
			e.v = e.has ? (float)atof(buf) : 0.0f;
			IniCacheLock();
			if(g_iniCache.size() > 4000) g_iniCache.clear();
			g_iniCache[k] = e;
			IniCacheUnlock();
		}
		if(e.has && out) *out = e.v;
		return e.has;
	}
	void IniCachePut(const char * section, const char * key, float v)
	{
		const std::string k = IniCacheKey(section, key);
		IniEntry e = { true, v };
		IniCacheLock();
		g_iniCache[k] = e;
		IniCacheUnlock();
	}

	bool ModOn();
	float MomentumHitBonus(DWORD now);
	bool SetGMSTFloat(const char * name, float value);
	void ApplyHealthGMST();
	void ApplyResistGMST();
	void ApplyStaminaGMST();

	void OnConfigLoaded();
	void LoadConfig()
	{
		IniCacheClear();
		Config & c = g_cfg;
		c.enabled		= IniI("Interruptores", "Mod", 1);
		c.applyPlayer	= IniI("Interruptores", "Player", 1);
		c.applyNPCs		= IniI("Interruptores", "NPCs", 1);

		c.staggerMode	= IniI("Stagger", "StaggerMode", 0);
		c.nativeSlot	= IniI("Stagger", "NativeSlot", 1);
		GetPrivateProfileStringA("Stagger", "NativeEvent", "staggerStart", c.nativeEvent, sizeof(c.nativeEvent), g_iniPath);
		c.resetFraction	= IniF("Stagger", "ResetFraction", 1.0f);
		c.immuneSeconds	= IniF("Stagger", "ImmuneSeconds", 2.5f);
		c.model			= IniI("Stagger", "Model", 1);
		c.noFallMax		= IniI("Stagger", "NoFallMaxLevel", 2);		// v0.29.8: nivel maximo (1 leve .. 3 pesado; 0 = desligado) para gigantes, Draugr, Falmer e espectros de gelo
		c.behindDir		= IniF("Stagger", "BehindDirection", 0.3f);
		if(c.behindDir < 0.25f || c.behindDir >= 0.5f) c.behindDir = 0.3f;
		c.lightEnabled	= IniI("Stagger", "LightEnabled", 1);
		c.lightPlayer	= IniI("Stagger", "LightPlayer", 1);
		c.lightNpc		= IniI("Stagger", "LightNPCs", 1);
		c.lightCooldownMs = IniI("Stagger", "LightCooldownMs", 700);
		c.classDiffBase	= IniF("Classes", "DiffBase", 1.5f);
		c.classPostureFloor = IniF("Classes", "PostureFloor", 0.5f);
		c.classPoiseStep = IniF("Classes", "PoiseStepPerArmorClass", 0.35f);
		c.armorClassMid	= IniF("Classes", "ArmorMid", 40.0f);
		c.armorClassHeavy = IniF("Classes", "ArmorHeavy", 100.0f);
		c.lightWeightMax = IniF("Classes", "LightWeaponMaxWeight", 8.0f);
		c.midWeightMax	= IniF("Classes", "MediumWeaponMaxWeight", 16.0f);
		c.creatureMidMass = IniF("Classes", "CreatureMediumMass", 0.9f);
		c.creatureHeavyMass = IniF("Classes", "CreatureHeavyMass", 1.5f);
		c.magicClass	= IniI("Classes", "MagicClass", 2);
		c.newCost		= IniI("Stamina", "WeightCost", 1);
		c.swingBase		= IniF("Stamina", "SwingBase", 6.0f);
		c.swingPerWeight = IniF("Stamina", "SwingPerWeight", 0.9f);
		c.powerMult2	= IniF("Stamina", "PowerMult", 1.40f);
		c.bashMult2		= IniF("Stamina", "BashWeightMult", 1.5f);
		c.npcSwingCharge = IniI("Stamina", "NpcSwingCharge", 1);
		c.npcSwingRange	= IniF("Stamina", "NpcSwingRange", 3000.0f);
		c.zeroVanilla	= IniI("Stamina", "ZeroVanillaCosts", 1);
		c.blockStamFactor = IniF("Stamina", "BlockCostFactor", 0.35f);
		c.blockStamShield = IniF("Stamina", "BlockCostShieldMult", 0.6f);
		c.guardBreakPosture = IniF("Stamina", "GuardBreakPosturePercent", 0.0f);
		c.lowStamZone	= IniF("Stamina", "LowZoneFraction", 0.25f);
		c.lowStamRegen	= IniF("Stamina", "LowZoneRegenMult", 0.85f);
		c.lowStamPoise	= IniF("Stamina", "LowZonePoiseDamageMult", 1.25f);
		c.poiseRegenMid	= IniF("Stamina", "PoiseMidRegenMult", 0.9f);
		c.poiseRegenLow	= IniF("Stamina", "PoiseLowRegenMult", 0.8f);
		c.classRegen	= IniI("Stamina", "ClassRegen", 1);
		c.classRegenPenalty = IniF("Stamina", "ClassRegenPenalty", 0.10f);
		c.classRegenCombat[1] = IniF("Stamina", "CombatRegenClass1", 100.0f);	// v0.29.0: tabela por classe de armadura (em combate)
		c.classRegenCombat[2] = IniF("Stamina", "CombatRegenClass2", 90.0f);
		c.classRegenCombat[3] = IniF("Stamina", "CombatRegenClass3", 80.0f);
		c.classRegenCombat[0] = 0.0f;
		c.exhaustMaxSeconds = IniF("Exhaustion", "MaxSeconds", 8.0f);
		c.exhaustTargetPct = IniF("Exhaustion", "TargetPercent", 40.0f);
		c.exhRecoverStam = IniF("Exhaustion", "RecoverStamina", 50.0f);
		c.exhaustRegenFactor = IniF("Exhaustion", "RegenFactor", 0.6f);
		c.wornWeightMid	= IniF("Classes", "WornWeightMid", 8.0f);
		c.wornWeightHeavy = IniF("Classes", "WornWeightHeavy", 28.0f);
		c.wornMode		= IniI("Classes", "WornMode", 1);
		c.wornScoreMid	= IniF("Classes", "WornScoreMid", 0.20f);
		c.wornScoreHeavy = IniF("Classes", "WornScoreHeavy", 0.65f);
		c.hitchMs		= IniI("Diagnostics", "HitchMs", 120);
		c.animTier[1]	= IniI("Behavior", "LightAnim", 1);
		c.animTier[2]	= IniI("Behavior", "MediumAnim", 2);
		c.animTier[3]	= IniI("Behavior", "PoiseBreakAnim", 2);	// v0.29.16: golpe forte que quebra o poise = stagger grande (o leve usa o medio)
		c.animTier[4]	= IniI("Behavior", "PostureBreakAnim", 4);
		c.animTier[5]	= IniI("Behavior", "ParryAnim", 2);
		c.exhaustAnim	= IniI("Behavior", "ExhaustAnim", 2);	// v0.29.3: nivel Maxsu do stagger de um NPC sem estamina
		if(c.exhaustAnim < 1 || c.exhaustAnim > 4) c.exhaustAnim = 2;
		for(int q = 1; q <= 5; q++) if(c.animTier[q] < 1 || c.animTier[q] > 4) c.animTier[q] = (q > 4) ? 2 : q;
		c.suppressVanilla = IniI("Stagger", "SuppressVanilla", 1);	// v0.29.12: 1 = o stagger do jogo no jogador so passa se a postura/poise o permitir; nunca e engolido com o bloqueio premido
		c.npcGuardRules	= 0;	// v0.24.2: NPC guard rules (block suppression) removed; NPC AI stays vanilla
		c.npcBlockedMult = IniF("Damage", "BlockedMultNpc", 0.65f);
		c.npcPostureBlockedMult = IniF("Posture", "BlockedMultNpc", 0.70f);
		c.npcSwingPct = IniF("NpcStamina", "SwingPercent", 14.0f);
		c.npcBlockPct = IniF("NpcStamina", "BlockPercent", 22.0f);
		c.levelPoise	= IniF("Poise", "LevelBonus", 1.5f);
		c.atkLevelDmg	= IniF("Damage", "AttackerLevelMult", 0.35f);
		c.playerStaggerFloor = IniF("Poise", "PlayerStaggerFloor", 0.5f);
		c.legacyStagger	= IniI("Stagger", "LegacyForcedStagger", 0);
		c.behavior		= IniI("Stagger", "Behavior", 1);	// v0.29.16: eventos poise_* (Nemesis NahIDWin Behavior); sem o evento no grafo (criaturas) cai no stagger do jogo
		c.classPoiseMult[0] = 1.0f;
		c.classPoiseMult[1] = IniF("Poise", "ClassMult1", 2.2f);	// roupa / sem armadura (magos, Draugr)
		c.classPoiseMult[2] = IniF("Poise", "ClassMult2", 1.5f);	// leve / media
		c.classPoiseMult[3] = IniF("Poise", "ClassMult3", 1.35f);	// pesada
		c.orcPoiseMult	= IniF("PoiseRace", "Orc", 1.30f);
		c.redEnabled	= IniI("Interruptores", "PoiseReduction", 1);
		c.redClass[0]	= 0.0f;
		c.redClass[1]	= IniF("PoiseReduction", "Class1", 0.35f);
		c.redClass[2]	= IniF("PoiseReduction", "Class2", 0.50f);
		c.redClass[3]	= IniF("PoiseReduction", "Class3", 0.65f);
		c.redNpc		= IniF("PoiseReduction", "NpcScale", 1.0f);
		c.redPlayer		= IniF("PoiseReduction", "PlayerScale", 1.0f);
		c.holdEnabled	= IniI("PoiseHold", "Enabled", 1);
		c.holdPlayer	= IniI("PoiseHold", "Player", 0);
		c.holdHeavySeconds = IniF("PoiseHold", "HeavySeconds", 3.0f);
		c.holdStyle		= IniI("PoiseHold", "Style", 0);
		c.holdMarkExec	= IniI("PoiseHold", "MarkExecution", 0);
		c.playerPostureBleed = IniI("Posture", "PlayerBleedReaction", 0);
		c.holdRepeatMs	= IniI("PoiseHold", "RepeatMs", 1500);
		c.blockResend	= IniI("Block", "ResendAfterStagger", 1);
		c.creatureDmgMult = IniF("Damage", "CreatureDamageMult", 0.55f);
		c.giantDmgMult	= IniF("Damage", "GiantDamageMult", 0.40f);
		c.exhaustBlockMult = IniF("Exhaustion", "BlockedDamageMult", 1.8f);
		c.exhaustBlockActions = IniI("Exhaustion", "BlockActions", 0);
		c.exhaustBlockInput = IniI("Exhaustion", "BlockAttackInput", 1);	// v0.37.0: exausto = o botao de ataque (mao direita e golpe forte) nem chega ao jogo
		c.exhAtkDmgMult	= IniF("Exhaustion", "AttackDamageMult", 0.4f);
		c.exhAtkPoiseMult = IniF("Exhaustion", "AttackPoiseMult", 0.5f);
		c.selfPoiseLight = IniF("Exhaustion", "SelfPoiseLightPercent", 25.0f);
		c.selfPoiseHeavy = IniF("Exhaustion", "SelfPoiseHeavyPercent", 30.0f);
		c.brokenSeconds	= IniF("Posture", "PlayerBrokenSeconds", 4.0f);
		c.brokenDmgMult	= IniF("Posture", "PlayerBrokenDamageMult", 2.0f);
		c.staggerGuardMs = IniI("NpcBlock", "NoGuardAfterStaggerMs", 900);
		c.npcBlockDelayMs = IniI("NpcBlock", "BlockStartDelayMs", 400);
		c.attackRecoverMs = IniI("NpcBlock", "AttackRecoverMs", 300);
		c.lockRepeatMs	= IniI("StaggerLock", "RepeatMs", 700);
		c.lockRetryMs	= IniI("StaggerLock", "RetryMs", 150);
		c.lockMaxRetries = IniI("StaggerLock", "MaxRetries", 3);
		c.tierMid		= IniF("Tiers", "MidFraction", 0.5f);
		c.tierLow		= IniF("Tiers", "LowFraction", 0.25f);
		c.postureTierHigh = IniF("Tiers", "PostureMultHigh", 0.25f);
		c.postureTierMid = IniF("Tiers", "PostureMultMid", 0.6f);
		c.postureTierLow = IniF("Tiers", "PostureMultLow", 1.0f);
		c.lockSecondsNpc = IniF("StaggerLock", "SecondsNpc", 3.0f);
		c.lockSecondsPlayer = IniF("StaggerLock", "SecondsPlayer", 2.0f);
		c.lockPostureMult = IniF("StaggerLock", "PostureMult", 3.0f);
		c.severePostureMult = IniF("Classes", "SeverePostureMult", 2.0f);
		c.lightCooldownPlayerMs = IniI("Stagger", "LightCooldownPlayerMs", 1500);
		c.mediumOnPower	= IniI("Stagger", "MediumOnPowerAttack", 1);

		c.massMult		= IniF("Poise", "MassMult", 20.0f);
		c.armorFrac		= IniF("Poise", "ArmorFraction", 0.5f);
		c.minPoise		= IniF("Poise", "MinPoise", 10.0f);
		c.armorAV		= IniI("Poise", "ArmorActorValue", 39);
		c.regenSeconds	= IniF("Poise", "RegenSeconds", 10.0f);
		c.regenDelay	= IniF("Poise", "RegenDelaySeconds", 3.0f);
		c.playerTakenMult = IniF("Poise", "PlayerTakenMult", 1.5f);
		c.poiseMaxScalePlayer = IniF("Poise", "MaxScalePlayer", 4.5f);
		c.poiseMaxScaleNpc = IniF("Poise", "MaxScaleNPC", 9.0f);
		c.npcTakenMult	= IniF("Poise", "NPCTakenMult", 2.5f);

		c.postureEnabled	= IniI("Interruptores", "Posture", 1);
		c.postureBase		= IniF("Posture", "Base", 100.0f);
		c.postureHealthFrac	= IniF("Posture", "HealthFraction", 0.3f);
		c.postureArmorFrac	= IniF("Posture", "ArmorFraction", 0.3f);
		c.postureDifficulty	= IniF("Posture", "Difficulty", 1.0f);
		c.postureDamageMult	= IniF("Posture", "DamageMult", 1.0f);
		c.postureBlockedMult = IniF("Posture", "BlockedMult", 0.12f);
		c.postureRegenSeconds = IniF("Posture", "RegenSeconds", 60.0f);
		c.postureRegenDelay	= IniF("Posture", "RegenDelaySeconds", 3.0f);
		c.postureResetFraction = IniF("Posture", "ResetFraction", 0.0f);
		c.postureLowHealthBonus = IniF("Posture", "LowHealthBonus", 1.0f);
		c.postureScalePlayer = IniF("Posture", "ScalePlayer", 5.0f);
		c.postureScaleNpc	= IniF("Posture", "ScaleNPC", 5.0f);
		c.bleedSeconds		= IniF("Posture", "BleedOutSeconds", 4.0f);
		c.bleedExtraImmune	= IniF("Posture", "BleedOutImmuneSeconds", 5.0f);

		c.stamEnabled		= IniI("Interruptores", "Stamina", 1);
		c.swingCostPlayer	= IniF("Stamina", "SwingCostPlayer", 10.0f);
		c.hitCostNpc		= IniF("Stamina", "HitCostNPC", 0.0f);
		static const float typeMultDefault[13] = { 0.6f, 1.0f, 0.6f, 1.2f, 1.3f, 1.3f, 1.45f, 0.8f, 0.6f, 0.0f, 1.0f, 0.5f, 0.8f };
		for(int i = 0; i < 13; i++)
		{
			char key[24];
			_snprintf_s(key, sizeof(key), _TRUNCATE, "TypeMult%d", i);
			c.typeMult[i] = IniF("Stamina", key, typeMultDefault[i]);
		}
		c.powerCostMult		= IniF("Stamina", "PowerAttackMult", 1.5f);
		c.bashCostMult		= IniF("Stamina", "BashMult", 1.0f);
		c.armorCostFactor	= IniF("Stamina", "ArmorCostFactor", 0.25f);
		c.armorRegenEnabled	= IniI("Stamina", "ArmorRegenEnabled", 1);
		c.armorRegenFactor	= IniF("Stamina", "ArmorRegenFactor", 0.3f);

		c.exhaustEnabled	= IniI("Interruptores", "Exhaustion", 1);
		c.exhaustSeconds	= IniF("Exhaustion", "Seconds", 5.0f);
		c.exhaustCooldown	= IniF("Exhaustion", "CooldownSeconds", 8.0f);
		c.exhStopSec		= IniF("Exhaustion", "StopSeconds", 1.5f);
		c.exhReenter		= IniI("Exhaustion", "ReenterOnSwing", 1);
		c.exhaustNpc		= IniI("Interruptores", "ExhaustionNPCs", 1);
		c.exhaustDmgMult	= IniF("Exhaustion", "PoiseDamageMult", 1.5f);
		c.npcExhaustSeconds	= IniF("Exhaustion", "NpcSeconds", 5.0f);
		c.npcStamFloorPct	= IniF("Exhaustion", "NpcStaminaFloorPercent", 25.0f);
		c.npcExhaustRecoverPct = IniF("Exhaustion", "NpcRecoverPercent", 50.0f);
		c.regenEnabled		= IniI("Stamina", "CombatRegenEnabled", 1);
		c.regenCombatPct	= IniF("Stamina", "CombatRegenPercent", 150.0f);
		c.regenDelayMs		= IniI("Stamina", "CombatRegenDelayMs", 250);
		c.stOwnRegen		= IniI("Stamina", "OwnRegen", 1);
		c.stZeroCosts		= IniI("Stamina", "ZeroVanillaCosts", 1);
		c.stCombatGmst		= IniF("Stamina", "CombatRegenGMST", 1.0f);
		c.stDelayMax		= IniF("Stamina", "RegenDelayMax", 0.0f);
		c.stDamagedDelay	= IniF("Stamina", "DamagedRegenDelay", 0.0f);
		c.regenBlockFactor	= IniF("Stamina", "CombatRegenBlockFactor", 0.4f);

		c.giantMass		= IniF("BigCreatures", "GiantMassMin", 3.0f);

		c.poiseWarnFraction	= IniF("TrueHUD", "PoiseWarnFraction", 0.3f);

		c.parryEnabled		= IniI("Interruptores", "Parry", 1);
		c.logPlayerDamage	= IniI("Diagnostics", "LogPlayerDamage", 1);
		c.powerOwnCost		= IniF("Stamina", "PowerAttackOwnCost", 0.0f);
		c.parryWindowMs		= IniI("Parry", "WindowMs", 1000);
		if(c.parryWindowMs < 100) c.parryWindowMs = 100;
		if(c.parryWindowMs > 2000) c.parryWindowMs = 2000;
		c.nativeSound		= IniI("Parry", "NativeSound", 1);
		c.blockSound		= IniI("Parry", "NativeBlockSound", 1);
		c.blockReact		= IniI("Parry", "BlockReactEvents", 1);
		c.blockReactStopMs	= IniI("Parry", "BlockReactStopMs", 0);
		GetPrivateProfileStringA("Parry", "BlockHitEvent", "blockHitStart", c.blockHitEvent, sizeof(c.blockHitEvent), g_iniPath);
		GetPrivateProfileStringA("Parry", "BlockHitStopEvent", "blockHitStop", c.blockHitStopEvent, sizeof(c.blockHitStopEvent), g_iniPath);
		c.parryAttackerPosture = IniF("Parry", "AttackerPostureFraction", 0.10f);
		c.parryAttackerStagger = IniI("Parry", "AttackerStagger", 1);
		c.parryDefPostureRecover = IniF("Parry", "DefenderPostureRecoverFraction", 0.15f);
		c.parryDefPoiseRecover = IniF("Parry", "DefenderPoiseRecoverFraction", 0.25f);
		c.parryFx			= IniI("Parry", "Effects", 1);
		c.parryNoDamage		= IniI("Parry", "NoDamage", 1);
		c.parryCooldownMs	= IniI("Parry", "CooldownMs", 200);
		c.parryPerfectMs	= IniI("Parry", "PerfectWindowMs", 120);
		c.parryNpcEnabled	= IniI("Parry", "NpcEnabled", 0);
		c.parryCheckUnblockable = IniI("Parry", "CheckUnblockable", 1);
		c.parryRequireHeld	= IniI("Parry", "RequireHeld", 1);
		c.parryDefStaminaRecover = IniF("Parry", "DefenderStaminaRecoverFraction", 0.30f);
		c.parryCapMs = IniI("Parry", "StaminaCapMs", 1500);
		c.parryAttackerStamina = IniF("Parry", "AttackerStaminaDrain", 20.0f);
		c.parryFrontAngle	= IniI("Parry", "FrontAngleDegrees", 100);
		c.blockDrain		= IniI("Interruptores", "BlockDrain", 1);
		c.blockDrainBase	= IniF("Block", "AttackerStamina", 10.0f);
		c.blockDrainPower	= IniF("Block", "PowerAttackMult", 1.5f);

		c.livesEnabled	= IniI("Interruptores", "ExtraLives", 1);
		c.livesLevel2	= IniI("Lives", "Level2", 30);
		c.livesLevel3	= IniI("Lives", "Level3", 60);
		c.livesHealthPct = IniF("Lives", "HealthPercent", 50.0f);
		c.livesGoldPct	= IniF("Lives", "GoldLossPercent", 25.0f);
		c.livesInvuln	= IniF("Lives", "InvulnSeconds", 3.0f);
		c.livesEssential = IniI("Lives", "EssentialBleedout", 1);
		c.execEnabled	= 0;
		c.execBigKill	= IniI("Execution", "KillBigCreatures", 0);
		c.execMeleeOnly	= IniI("Execution", "MeleeOnly", 1);
		c.execRange		= IniF("Execution", "Range", 0.0f);	// v0.29.5: 0 = sem limite de distancia (o gatilho e o golpe que acerta)
		c.execChance	= IniF("Execution", "Chance", 100.0f);
		c.execPowerChance = IniF("Execution", "PowerAttackChance", 100.0f);
		c.combatGate = IniI("Interruptores", "CombatGate", 1);
		c.combatHold = IniF("CombatGate", "HoldSeconds", 8.0f);
		if(c.combatHold < 2.0f) c.combatHold = 2.0f;
		{	// v0.34.0: sem opcao "desligado". Style 0 vanilla/VioLens, 1 VioLens + animacao de script, 2 Kokusen, 3 Inpa original. Sem Style, le o Mode antigo (0->1, 2->3).
			const int sty = IniI("Execution", "Style", -1);
			static const int styMap[3] = { 1, 3, 4 };
			if(sty >= 0 && sty <= 2) c.execMode = styMap[sty];
			else if(sty > 2) c.execMode = 1;	// v0.35.0: "Inpa original" saiu; quem o tinha fica no Vanilla/VioLens
			else { c.execMode = IniI("Execution", "Mode", 1); if(c.execMode == 0 || c.execMode == 5) c.execMode = 1; else if(c.execMode == 2) c.execMode = 3; }
		}	// 0 desligado (padrao), 1 vanilla/VioLens (golpe letal), 2 so animacao (Inpa), 3 ambos, 4 Kokusen (v0.29.3)
		if(c.execMode < 0 || c.execMode > 5) c.execMode = 0;	// v0.29.19: 5 = Inpa original (a DLL nao intervem na execucao)
		c.kokusenAnim = IniI("Kokusen", "Animation", 1);	// v0.29.3: 1 = animacao pareada (Papyrus); 0 = golpe letal sem animacao propria (o jogo escolhe)
		// v0.29.14: modos 1/3 = caminho do Inpa (poisebreak + global zzzSekiro_killmove = 1): o dano nao e tocado, o motor decide a execucao no golpe do jogador
		c.inpaVanilla = (c.execMode == 1 || c.execMode == 3) ? 1 : 0;
		// v0.31.0: Vanilla/VioLens (modos 1 e 3) ligados a POSTURA: a quebra abre a janela e o proximo golpe do jogador e letal (o motor/VioLens escolhe a animacao)
		c.execLethal = ((c.execMode == 4 && !c.kokusenAnim) || c.execMode == 1 || c.execMode == 3) ? 1 : 0;
		c.execKey = IniI("Interruptores", "ExecuteKey", 1);
		c.execKeyRange = IniF("Execution", "KeyRange", 250.0f);
		if(c.execKeyRange < 50.0f) c.execKeyRange = 50.0f;
		c.execLethalAt = IniI("Execution", "LethalAt", 0);	// 0 = a quebra de postura abre a janela e o PROXIMO golpe do jogador e a execucao; 1 = o proprio golpe que quebra
		c.fatalFlag = IniI("Execution", "FatalFlag", 1);	// 1 = o golpe letal chega ao motor marcado como fatal (assim o motor escolhe a animacao vanilla/VioLens)
		c.execEnabled = (c.execMode != 0 && c.execMode != 5) ? 1 : 0;
		c.creatureSwingPct = IniF("NpcStamina", "CreatureSwingPercent", 25.0f);	// v0.29.2: ataques de criaturas sem arma
		c.creaturePowerPct = IniF("NpcStamina", "CreaturePowerPercent", 45.0f);
		c.npcPowerMult = IniF("NpcStamina", "PowerMult", 2.0f);		// v0.29.19: golpe forte de NPC com arma = x2.0 do golpe normal; bash x1.5
		c.npcBashMult = IniF("NpcStamina", "BashMult", 1.5f);
		c.creatureRegenPauseMs = IniI("NpcStamina", "CreatureRegenPauseMs", 1500);	// v0.29.19: criaturas e gigantes: a regeneracao de estamina para este tempo depois de atacar/bloquear
		if(c.creatureRegenPauseMs < 0) c.creatureRegenPauseMs = 0;
		c.creatureRegenPct = IniF("NpcStamina", "CreatureRegenPercent", 5.0f);
		if(c.creatureRegenPct < 0.0f) c.creatureRegenPct = 0.0f;
		// v0.29.19: impeto (momentum): armas pequenas e punhos; cada golpe que acerta dentro da janela sobe um nivel e aumenta o dano de poise e de postura
		c.momEnabled = IniI("Interruptores", "Kocho", 1);
		c.momNpc = IniI("Interruptores", "KochoNPC", 0);
		c.momAll = IniI("Momentum", "AllWeapons", 1);
		c.momDmgPct = IniF("Momentum", "DamagePercent", 30.0f) / 100.0f;
		c.momWindowMs = (int)(IniF("Momentum", "WindowSeconds", 2.0f) * 1000.0f);
		c.momLevels = IniI("Momentum", "Levels", 5);
		c.momDecay = IniF("Momentum", "DecayPerSecond", 1.0f); if(c.momDecay < 0.0f) c.momDecay = 0.0f;	// v0.34.0: depois da janela o nivel desce aos poucos, nao a zero
		c.momVariety = IniF("Momentum", "VarietyBonus", 1.5f); if(c.momVariety < 1.0f) c.momVariety = 1.0f;	// v0.34.0: trocar de tipo de golpe (leve/forte/escudo) rende mais
		if(c.momLevels < 1) c.momLevels = 1;
		c.momCapPlayer = IniF("Momentum", "PlayerCap", 2.0f);
		c.momCapNpc = IniF("Momentum", "NpcCap", 2.0f);
		c.momPowerInc = IniF("Momentum", "PowerHitLevels", 1.5f);
		c.momBashInc = IniF("Momentum", "BashHitLevels", 1.2f);
		c.momPoiseLoss = IniF("Momentum", "LosePoisePercent", 50.0f);
		c.lockProtectNpc = IniF("StaggerLock", "ProtectSecondsNpc", 2.0f);	// v0.29.1
		c.lockProtectPlayer = IniF("StaggerLock", "ProtectSecondsPlayer", 2.0f);
		if(c.lockProtectNpc < 0.0f) c.lockProtectNpc = 0.0f; if(c.lockProtectPlayer < 0.0f) c.lockProtectPlayer = 0.0f;
		c.npcScanMs = IniI("Stamina", "NpcScanMs", 1000);	// v0.29.1: 0 = so NPCs que ja tiveram um golpe
		if(c.npcScanMs != 0 && c.npcScanMs < 300) c.npcScanMs = 300;
		c.gbDmgMult		= IniF("GuardBreak", "DamageMult", 1.1f);
		c.lockPostureCapPct = IniF("StaggerLock", "PostureCapPercent", 15.0f);
		c.bossPoiseMult	= IniF("Bosses", "PoiseMult", 1.5f);
		c.bossPostureMult = IniF("Bosses", "PostureMult", 1.5f);
		c.bigPoiseMult	= IniF("BigCreatures", "PoiseMult", 1.5f);
		c.bigPostureMult = IniF("BigCreatures", "PostureMult", 1.5f);
		{
			static const char * const cn[8] = {"Humanoid","Undead","SmallBeast","Beast","Giant","Dragon","Construct","Daedra"};
			static const float dp[8] = {1.0f,1.0f,0.6f,1.0f,1.0f,1.0f,1.3f,1.2f};
			static const float da[8] = {1.0f,1.0f,1.0f,1.0f,1.0f,1.0f,1.0f,1.0f};
			for(int i = 0; i < 8; i++)
			{
				char k[48];
				sprintf_s(k, "%sPoise", cn[i]);	c.clsPoise[i]	= IniF("ActorClass", k, dp[i]);
				sprintf_s(k, "%sPosture", cn[i]);	c.clsPosture[i]	= IniF("ActorClass", k, dp[i]);
				sprintf_s(k, "%sAttack", cn[i]);	c.clsAtk[i]	= IniF("ActorClass", k, da[i]);
			}
		}
		c.bossEnabled	= IniI("Interruptores", "Bosses", 1);
		c.bossLevelMargin	= IniI("Bosses", "LevelMargin", 7);
		c.bigAtkNormal	= IniI("BigCreatures", "AttackClassNormal", 2);
		c.bigAtkPower	= IniI("BigCreatures", "AttackClassPower", 3);
		c.bigPoiseRegen	= IniF("BigCreatures", "PoiseRegenMult", 0.55f);
		c.bigPostureRegen = IniF("BigCreatures", "PostureRegenMult", 0.55f);
		if(c.bigAtkNormal < 1) c.bigAtkNormal = 1;
		if(c.bigAtkNormal > 4) c.bigAtkNormal = 4;
		if(c.bigAtkPower < 1) c.bigAtkPower = 1;
		if(c.bigAtkPower > 4) c.bigAtkPower = 4;
		if(c.bigPoiseRegen < 0.05f) c.bigPoiseRegen = 0.05f;
		if(c.bigPostureRegen < 0.05f) c.bigPostureRegen = 0.05f;
		c.magicDotMs	= IniI("Magic", "DotIntervalMs", 1000);
		c.magicDotMult	= IniF("Magic", "DotPoiseMult", 0.5f);
		c.deflectEnabled = IniI("Interruptores", "Deflect", 1);
		c.deflectRequireParry = IniI("Magic", "DeflectRequireParry", 0);
		c.deflectRecast	= IniI("Magic", "DeflectRecast", 1);
		c.diffManagePlayer = IniI("Difficulty", "ManagePlayerDamage", 0);
		c.diffManageNpc    = IniI("Difficulty", "ManageNpcDamage", 0);
		c.diffPlayerPct    = IniI("Difficulty", "PlayerDamagePercent", 100);
		c.diffNpcPct       = IniI("Difficulty", "NpcDamagePercent", 100);
		if(c.diffPlayerPct < 1) c.diffPlayerPct = 1; if(c.diffPlayerPct > 500) c.diffPlayerPct = 500;
		if(c.diffNpcPct < 1) c.diffNpcPct = 1; if(c.diffNpcPct > 500) c.diffNpcPct = 500;
		c.deflectCostWeapon = IniF("Magic", "DeflectCostWeapon", 0.6f);
		c.deflectCostShield = IniF("Magic", "DeflectCostShield", 0.4f);
		c.deflectRetWeapon = IniF("Magic", "DeflectReturnWeapon", 0.7f);
		c.deflectRetShield = IniF("Magic", "DeflectReturnShield", 1.0f);
		c.deflectPoiseFactor = IniF("Magic", "DeflectPoiseFactor", 1.0f);
		c.deflectPostureFactor = IniF("Magic", "DeflectPostureFactor", 1.0f);
		c.deflectWindowMs = IniF("Magic", "DeflectWindowMs", 2500.0f);
		c.perilEnabled	= IniI("Interruptores", "Perilous", 1);
		c.perilChance	= IniI("Perilous", "ChancePercent", 25);
		c.perilWindowMs	= IniI("Perilous", "WindowMs", 1300);
		c.perilCooldown	= IniF("Perilous", "CooldownSeconds", 12.0f);
		c.perilDmgMult	= IniF("Perilous", "DamageMult", 1.5f);
		c.perilParryPosture = IniF("Perilous", "ParryPosture", 0.5f);
		c.perilRange	= IniF("Perilous", "Range", 700.0f);
		c.bossHealthPct	= IniF("Bosses", "HealthPercent", 100.0f);
		c.bossInvuln	= IniF("Bosses", "InvulnSeconds", 3.0f);
		c.bossLevelRule	= IniI("Bosses", "UseLevelRule", 0);
		c.ignoreOwnSpells	= IniI("Diagnostics", "IgnoreOwnSpells", 1);

		c.weightMult		= IniF("Damage", "WeightMult", 0.5f);
		c.attackerMassMult	= IniF("Damage", "AttackerMassMult", 1.0f);
		static const float typeDefault[10] = { 3.0f, 5.0f, 3.0f, 6.0f, 7.0f, 10.0f, 12.0f, 4.0f, 3.0f, 7.0f };
		for(int i = 0; i < 10; i++)
		{
			char key[24];
			_snprintf_s(key, sizeof(key), _TRUNCATE, "TypeBase%d", i);
			c.typeBase[i] = IniF("Damage", key, typeDefault[i]);
		}
		c.unarmedMult		= IniF("Damage", "UnarmedMult", 1.0f);
		c.creatureBase		= IniF("Damage", "CreatureBase", 6.0f);
		c.magicDamage		= IniF("Damage", "MagicDamage", 4.0f);
		c.staggerStatMult	= IniF("Damage", "WeaponStaggerMult", 1.0f);
		c.powerMult			= IniF("Damage", "PowerAttackMult", 2.0f);
		c.bashMult			= IniF("Damage", "BashMult", 1.5f);
		c.blockedMult		= IniF("Damage", "BlockedMult", 0.15f);
		c.sneakMult			= IniF("Damage", "SneakMult", 1.0f);
		c.rangedMult		= IniF("Damage", "RangedMult", 0.8f);

		c.trueHudMode	= IniI("Interruptores", "TrueHUD", 1);
		if(c.trueHudMode < 0 || c.trueHudMode > 2) c.trueHudMode = 1;
		c.hudFlash		= IniI("TrueHUD", "FlashOnBreak", 1);
		c.language		= IniI("Menu", "Language", 0);
		c.healthEnabled	= IniI("Interruptores", "Health", 1);
		c.resMaxRes		= IniF("Resist", "MaxResistance", -1.0f);	// fPlayerMaxResistance
		c.resMaxArmor	= IniF("Resist", "MaxArmorRating", -1.0f);	// fMaxArmorRating
		c.resShield		= IniF("Resist", "ShieldBlockBase", -1.0f);	// fShieldBaseFactor
		c.resWeapon		= IniF("Resist", "WeaponBlockBase", -1.0f);	// fBlockWeaponBase
		c.resBlockMax	= IniF("Resist", "BlockMax", -1.0f);		// fBlockMax (teto da fracao de dano que o bloqueio absorve)
		c.healthTaken	= IniF("Health", "TakenMult", 1.0f);
		c.healthDealt	= IniF("Health", "DealtMult", 1.0f);
		c.bleedDamageMult = IniF("Health", "BleedOutDamageMult", 1.0f);

		c.diag			= IniI("Diagnostics", "Enabled", 1);
		c.logHitsMax	= IniI("Diagnostics", "LogHitsMax", 400);
		c.summarySec	= IniI("Diagnostics", "SummarySeconds", 30);
		c.dumpVtable	= IniI("Diagnostics", "DumpVtable", 0);
		c.logPlayerEvents = IniI("Diagnostics", "LogPlayerEvents", 1);

		// v0.26: modos de desempenho (0 normal, 1 leve, 2 minimo)
		// v0.26.2: chaves de desligar (so para diagnostico: cada uma desliga uma funcao; os ganchos so mudam ao reiniciar o jogo)
		c.dbgNoHealth = IniI("Debug", "DisableHealthHook", 0);
		c.dbgNoNotify = IniI("Debug", "DisableNotifyHook", 0);
		c.dbgNoBlockStam = IniI("Debug", "DisableBlockStamina", 0);
		c.dbgNoParry = IniI("Debug", "DisableParryWindow", 0);
		if(c.dbgNoHealth || c.dbgNoNotify || c.dbgNoBlockStam || c.dbgNoParry)
			_MESSAGE("DEBUG SWITCHES ON: health hook off=%d, animation hook off=%d, block stamina off=%d, parry window off=%d", c.dbgNoHealth, c.dbgNoNotify, c.dbgNoBlockStam, c.dbgNoParry);
		c.perfMode = IniI("Performance", "Mode", 0);
		c.statCache = IniI("Performance", "StatCache", 1);		// v0.27.0: cache dos stats por ator (1 s)
		c.tableCache = IniI("Performance", "TableCache", 1);	// v0.27.0: tabela de armas pre-calculada
		c.nativeSwing = IniI("Performance", "NativeSwing", 2);	// v0.28.0 (Etapa C): a DLL cobra o golpe do jogador (o Papyrus deixa de o fazer)
		c.nativeEquip = IniI("Performance", "NativeEquipment", 1);	// v0.28.0: a DLL le o equipamento do jogador (o Papyrus deixa de o fazer)
		c.tickMs = 0;
		if(c.perfMode >= 1)
		{
			c.diag = 0; c.hitchMs = 0;
			c.tickMs = (c.perfMode == 1) ? 60 : 120;
		}

		WIN32_FILE_ATTRIBUTE_DATA fad;
		if(GetFileAttributesExA(g_iniPath, GetFileExInfoStandard, &fad)) g_iniTime = fad.ftLastWriteTime;

		_MESSAGE("parry: DLL window %d ms (native sound %d, block sound %d)", c.parryWindowMs, c.nativeSound, c.blockSound);
		_MESSAGE("performance mode %d (tick throttle %d ms, diag %d), stat cache %d, weapon table %d, native equipment %d, native swing %d", c.perfMode, c.tickMs, c.diag, c.statCache, c.tableCache, c.nativeEquip, c.nativeSwing);
		_MESSAGE("config: enabled=%d player=%d npcs=%d staggerMode=%d (slot %d, '%s') posture=%d (difficulty %.2f) trueHud=%d diag=%d  [%s]",
			c.enabled, c.applyPlayer, c.applyNPCs, c.staggerMode, c.nativeSlot, c.nativeEvent, c.postureEnabled, c.postureDifficulty, c.trueHudMode, c.diag, g_iniPath);
		_MESSAGE("execution: mode=%d kokusenAnim=%d lethal=%d lethalAt=%d fatalFlag=%d bigKill=%d", c.execMode, c.kokusenAnim, c.execLethal, c.execLethalAt, c.fatalFlag, c.execBigKill);
		ApplyHealthGMST();
		ApplyResistGMST();
		ApplyStaminaGMST();
		OnConfigLoaded();
	}

	void MaybeReloadConfig(DWORD now)
	{
		if(now - g_lastReloadCheck < 2000) return;
		g_lastReloadCheck = now;
		WIN32_FILE_ATTRIBUTE_DATA fad;
		if(!GetFileAttributesExA(g_iniPath, GetFileExInfoStandard, &fad)) return;
		if(fad.ftLastWriteTime.dwLowDateTime != g_iniTime.dwLowDateTime || fad.ftLastWriteTime.dwHighDateTime != g_iniTime.dwHighDateTime)
		{
			_MESSAGE("ini changed on disk - reloading");
			LoadConfig();
		}
	}

	// ------------------------------------------------------------------ estado do poise
	struct PoiseState
	{
		bool	isPl;
		float	cur;			// poise atual (desce com os golpes)
		float	max;
		DWORD	lastHit;
		DWORD	lastTick;
		DWORD	immuneUntil;	// (legado)
		DWORD	staggerUntil;	// NPC em stagger do mod: sem guarda ate aqui
		DWORD	lockUntil;		// staggerlock: poise a zero ate aqui; no fim o poise enche
		DWORD	lethalFrom;		// v0.29.10: a janela letal so vale a partir daqui (0 = logo)
		DWORD	lethalUntil;		// v0.29.2: modo de execucao 1/3: o proximo golpe do jogador a este alvo e letal (o jogo escolhe a animacao vanilla/VioLens)
		DWORD	protUntil;		// v0.29.1: depois do lock o poise enche e fica protegido (sem nova quebra) ate aqui
		float	pCur;			// postura atual (SOBE com os golpes; ao chegar a pMax: BleedOut)
		float	pMax;
		DWORD	pLastHit;
		DWORD	pTick;
		DWORD	bleedUntil;		// em BleedOut ate este momento (e imune ate bleedImmuneUntil)
		DWORD	bleedImmuneUntil;
		DWORD	lightUntil;		// proximo stagger leve permitido a partir daqui
		DWORD	exhaustReadyAt;	// proxima exaustao permitida a partir daqui
		DWORD	exhaustUntil;	// exausto (leva mais dano de poise/postura) ate aqui
		DWORD	invulnUntil;	// sem dano de vida ate aqui (vida extra / bleedout de boss)
		int		bossUsed;		// boss: a vida extra ja foi gasta
		DWORD	lastExec;		// ultima execucao pedida
		DWORD	gbUntil;		// guarda quebrada ate aqui (dano extra)
		bool	big;			// v0.29.0: criatura grande (regeneracao do poise/postura mais lenta)
		int		lockTier;		// v0.29.16: stagger (1-4) em que o poise quebrado fica preso durante o lock (0 = nao preso)
		UInt32	lockAtk;		// v0.29.16: quem quebrou o poise (direcao do stagger)
		DWORD	recoverFor;		// v0.30.0: bleedUntil ja tratado pelo vigia de recuperacao (0 = nenhum)
	};
	typedef std::map<UInt32, PoiseState> StateMap;

	struct LockHolder { LockHolder() { InitializeCriticalSection(&cs); } CRITICAL_SECTION cs; };
	LockHolder	g_lockHolder;
	StateMap	g_states;

	// contadores e estatisticas (diagnostico)
	volatile DWORD	g_powerIntent = 0;		// o jogo mandou um "attackPowerStart*" ao jogador (golpe forte a comecar)
	struct NpcPower { DWORD seen, paid; };
	std::map<UInt32, NpcPower> g_npcPower;
	volatile DWORD	g_powerUntil = 0;		// um golpe forte esta a comecar (o balanco seguinte nao paga duas vezes)


	volatile LONG	g_parries = 0;
	volatile LONG	g_parryLogged = 0;
	volatile DWORD	g_parryUntil = 0;		// janela do parry: o jogador carregou no bloqueio ha pouco
	volatile DWORD	g_parryReadyAt = 0;		// ate quando a janela esta em recarga
	volatile LONG	g_parryHitDone = 0;		// o parry desta janela ja foi confirmado
	struct PerilSlot { int prev; DWORD ready; DWORD until; };
	std::map<UInt32, PerilSlot> g_peril;
	DWORD g_perilTick = 0;
	std::map<UInt32, DWORD> g_hostile;		// inimigos do jogador: id -> ultimo golpe trocado com o jogador
	volatile DWORD	g_execTick = 0;			// ultima execucao pedida (vigia da vida do jogador)
	struct FleeSlot { int combat; DWORD lastLog; int seen; };
	std::map<UInt32, FleeSlot> g_flee;
	DWORD g_fleeTick = 0;
	extern volatile DWORD g_exhaustBlockUntil;
	extern volatile LONG g_playerExhausted;
	extern volatile DWORD g_selfLockUntil;
	volatile LONG	g_plWeaponType = -1;	// v0.26.4: type of the last weapon the player hit with (picks the parry sound)
	volatile LONG	g_leftType = 0;			// tipo do item da mao esquerda (Papyrus GetEquippedItemType: 10 = escudo)
	volatile LONG	g_deflectOn = 0;		// parry numa magia: enquanto segurar o bloqueio, a magia e devolvida
	volatile DWORD	g_deflectStart = 0;
	volatile UInt32	g_parryAtkId = 0;		// anti-duplicacao: um ataque conta um parry so
	volatile DWORD	g_parryAtkTick = 0;
	struct MagicAtk { UInt32 id; DWORD tick; };
	MagicAtk		g_magicAtk[4];			// atacantes de magia recentes do jogador
	struct DotEntry { UInt32 key; DWORD tick; };
	DotEntry		g_dot[16];				// limitador de dano continuo (por alvo+origem+feitico)
	DWORD			g_reflectTick[4];
	UInt32			g_reflectId[4];
	volatile DWORD	g_mainTid = 0;			// thread principal do jogo (os eventos do proprio jogo vem daqui; os do Papyrus vem da VM)
	volatile DWORD	g_blockDownTick = 0;	// ultima vez que o botao de bloqueio foi premido (parry nativo do modo Inpa)
	volatile DWORD	g_lastNativeBlockHitTick = 0;	// ultima vez que o motor disparou blockHitStart nativo no jogador
	volatile DWORD	g_lastSwingTick = 0;	// ultimo golpe do jogador (regeneracao em combate)
	volatile LONG	g_regenResend = 1;		// v0.29.12: reenviar a regeneracao ao script (novo save carregado)
	volatile LONG	g_blockHeld = 0;		// impede rearmar o parry enquanto o botao continua premido
	volatile LONG	g_blockInputLogCount = 0;
	volatile LONG	g_hdCalls = 0, g_hdParryZero = 0, g_hdBleed = 0, g_hdLogged = 0, g_hdPlayerLogged = 0;
	volatile LONG	g_postureBreaks = 0, g_lightSent = 0, g_mediumSent = 0;
	volatile LONG	g_hits = 0, g_applied = 0, g_breaks = 0, g_sent = 0, g_acks = 0, g_faults = 0, g_scriptReady = 0;
	volatile LONG	g_seq = 0;
	DWORD			g_latSum = 0, g_latMax = 0, g_latCount = 0;	// protegidos pelo lock
	DWORD			g_latKSum[8] = {0}, g_latKMax[8] = {0}, g_latKN[8] = {0};	// v0.28.0: o mesmo por tipo de evento (1-3 stagger, 4 bleedout, 5 pesado, 6 parry, 7 exaustao)
	volatile LONG	g_sinceAck = 0;		// v0.29.11: eventos de stagger enviados desde a ultima resposta do script
	DWORD			g_probeTick = 0;	// v0.29.11: ultimo evento deixado passar enquanto o script esta atrasado
	DWORD			g_sentTick[64];
	LONG			g_sentSeq[64];
	float			g_sentMag[64], g_sentDir[64];	// v0.29.3: magnitude (modelo Maxsu) e direccao do stagger enviado (lidas pelo Papyrus)
	DWORD			g_lastSummary = 0;
	volatile LONG	g_hitLogged = 0;
	volatile DWORD	g_playerShieldUntil = 0;
	volatile DWORD	g_lastPlayerBlockedTick = 0;
	volatile DWORD	g_playerBrokenUntil = 0;	// player posture broke: damage multiplier, stamina 0, no blocking	// while the player's poise is above the floor his vanilla hit reactions are suppressed (until this tick)
	bool			g_vtableDumped = false;

	void Lock()		{ EnterCriticalSection(&g_lockHolder.cs); }
	void Unlock()	{ LeaveCriticalSection(&g_lockHolder.cs); }

	// ------------------------------------------------------------------ v0.29.10: golpe letal marcado como FATAL para o motor
	// O motor decide a execucao (killmove vanilla/VioLens) olhando o golpe que ele proprio marcou como fatal (bit 0x20 nas flags do HitData; nos
	// logs do Core M0 os golpes que matam chegam assim). Um dano alterado depois, na funcao de vida, ja nao muda essa decisao.
	volatile DWORD	g_lethalAnyUntil = 0;
	bool ReadBytes(void * p, unsigned char * out, int n);
	void ArmLethal(PoiseState & st, DWORD now)
	{
		if(g_cfg.execLethalAt == 1) { st.lethalFrom = 0; st.lethalUntil = now + 800; }
		else
		{
			st.lethalFrom = now + 150;	// o golpe que quebra a postura ainda vai a meio: so os golpes seguintes contam
			st.lethalUntil = now + (DWORD)(g_cfg.bleedSeconds * 1000.0f);
		}
		if((LONG)(st.lethalUntil - g_lethalAnyUntil) > 0 || (LONG)(now - g_lethalAnyUntil) >= 0) g_lethalAnyUntil = st.lethalUntil;
	}
	inline bool LethalReady(const PoiseState & st, DWORD now)
	{
		return st.lethalUntil && (LONG)(now - st.lethalUntil) < 0 && (st.lethalFrom == 0 || (LONG)(now - st.lethalFrom) >= 0);
	}

	const UInt32	kHitFuncAddr = 0x006E4770;
	typedef void (__fastcall * HitFn)(void * self, void * edx, void * hit);
	HitFn			g_origHit = NULL;
	volatile void *	g_curHit = NULL;
	volatile DWORD	g_curHitTid = 0;

	// Marca o golpe como fatal. Devolve false se nao deu; before/after devolvem as flags e ex os campos (para o log de diagnostico)
	bool SetFatal(void * hit, UInt32 * before, UInt32 * after, float * f38, float * f3C, float * f40)
	{
		__try
		{
			UInt32 * fl = (UInt32 *)((UInt8 *)hit + 0x68);
			*before = *fl;
			*f38 = *(float *)((UInt8 *)hit + 0x38); *f3C = *(float *)((UInt8 *)hit + 0x3C); *f40 = *(float *)((UInt8 *)hit + 0x40);
			*fl |= 0x20;
			*after = *fl;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	void LogFatal(const char * how, UInt32 id, void * hit)
	{
		static volatile LONG n = 0;
		UInt32 b = 0, a = 0; float x = 0, y = 0, z = 0;
		if(!SetFatal(hit, &b, &a, &x, &y, &z)) return;
		if(g_cfg.diag && InterlockedIncrement(&n) <= 15)
			_MESSAGE("fatal flag (%s): victim=%08X flags %08X -> %08X  fields +38=%.1f +3C=%.1f +40=%.1f", how, id, b, a, x, y, z);
	}
	// vitima, atacante e flags do HitData (leitura protegida)
	bool ReadHitHeader(void * self, void * hit, UInt32 * victim, UInt32 * aggressor, UInt32 * flags)
	{
		__try
		{
			*victim = *(UInt32 *)((UInt8 *)self + 0x0C);
			*aggressor = *(UInt32 *)((UInt8 *)hit + 0x18);
			*flags = *(UInt32 *)((UInt8 *)hit + 0x68);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	// v0.35.0: multiplica o dano fisico (+38) e o total (+3C) do golpe ANTES de o motor o aplicar (o mesmo que o Valhalla faz). Devolve o total antes/depois.
	volatile UInt32 g_kochoVictim = 0; volatile float g_kochoTotal = 0.0f; volatile float g_kochoScale = 1.0f; volatile DWORD g_kochoAt = 0;
	bool ScaleHitDamage(void * hit, float mult, float * before, float * after)
	{
		__try
		{
			float * phys = (float *)((UInt8 *)hit + 0x38);
			float * tot = (float *)((UInt8 *)hit + 0x3C);
			const float t = *tot;
			if(!(t >= 0.0f) || !(t < 100000.0f) || !(*phys >= 0.0f) || !(*phys < 100000.0f)) return false;
			*before = t;
			if(mult != 1.0f) { *phys *= mult; *tot *= mult; }
			*after = *tot;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	ParryCore::ParryTier ParryTierActive(UInt32 defenderId, DWORD now);
	bool ParryWindowActive(DWORD now);
	bool DeflectBlocks(UInt32 attackerId, DWORD now);
	bool InFront(Actor * self, Actor * attacker);
	Actor * ActorFromHandle(UInt32 h);
	// v0.38.0 (Modo 0): o golpe aparado nao causa dano de vida. Zerado AQUI, antes de o motor o aplicar (no gancho de dano da vida ja era tarde:
	// o motor deixava ~1 de dano mesmo com o parry). Mesma condicao que o gancho de dano: janela do parry + atacante a frente.
	void ParryZeroHit(void * hit, UInt32 aggressorHandle)
	{
		const DWORD now = GetTickCount();
		Actor * attacker = ActorFromHandle(aggressorHandle);
		Actor * pl = (Actor *)Engine::Player();
		if(!attacker || !pl || attacker == pl) return;
		if(DeflectBlocks(attacker->formID, now)) return;
		ParryCore::ParryTier tier = ParryTierActive(0x14, now);
		if(tier == ParryCore::kNone || !InFront(pl, attacker))
		{
			ParryCore::LatchHitResult(0x14, attacker->formID, ParryCore::kNone, now);
			return;
		}
		ParryCore::LatchHitResult(0x14, attacker->formID, tier, now);
		float b = 0.0f, a = 0.0f;
		if(ScaleHitDamage(hit, 0.0f, &b, &a))
		{
			static volatile LONG logged = 0;
			if(InterlockedIncrement(&logged) <= 12)
				_MESSAGE("PARRY [%s]: hit damage %.1f zeroed before engine applied it (attacker %08X)", ParryCore::TierName(tier), b, attacker->formID);
		}
	}
	void __fastcall HitHook(void * self, void * edx, void * hit)
	{
		if(self && hit && g_cfg.parryNoDamage && ModOn())
		{
			UInt32 pv = 0, pa = 0, pf = 0;
			if(ReadHitHeader(self, hit, &pv, &pa, &pf) && pv == 0x14) ParryZeroHit(hit, pa);
		}
		if(self && hit && (g_cfg.diag || (g_cfg.momEnabled && g_cfg.momDmgPct > 0.0f)))
		{
			UInt32 victim = 0, aggressor = 0, flags = 0;
			if(ReadHitHeader(self, hit, &victim, &aggressor, &flags) && aggressor == 0x00100000 && !(flags & 0x1) && victim != 0x14)
			{
				const DWORD now = GetTickCount();
				const float bonus = MomentumHitBonus(now);
				float b = 0.0f, a = 0.0f;
				if(ScaleHitDamage(hit, 1.0f + bonus, &b, &a))
				{
					g_kochoVictim = victim; g_kochoTotal = a; g_kochoScale = 1.0f + bonus; g_kochoAt = now;
				}
			}
		}
		if(g_cfg.fatalFlag && self && hit && (LONG)(GetTickCount() - g_lethalAnyUntil) < 0)
		{
			UInt32 victim = 0, aggressor = 0, flags = 0;
			if(ReadHitHeader(self, hit, &victim, &aggressor, &flags) && aggressor == 0x00100000 && !(flags & 0x1) && victim != 0x14)
			{
				bool armed = false;
				Lock();
				{
					StateMap::iterator it = g_states.find(victim);
					if(it != g_states.end() && LethalReady(it->second, GetTickCount())) armed = true;
				}
				Unlock();
				if(armed) LogFatal("early", victim, hit);
			}
		}
		g_curHit = hit; g_curHitTid = GetCurrentThreadId();
		g_origHit(self, edx, hit);
		g_curHit = NULL;
	}
	// ---- Projectile::AddImpact hook (verificado no TESV.exe 1.9.32.0 via RTTI) ----
	// MissileProjectile vtable: 0x010D8DBC, slot 0xBD (offset 0x2F4) = 0x00799260 (ret 0x18, 6 args)
	// ArrowProjectile   vtable: 0x010D702C, slot 0xBD (offset 0x2F4) = 0x0078C1E0 (ret 0x18, 6 args)
	// Projectile::shooter handle offset: +0xB8 (verificado em 0x0079E9B0 -> LookupREFRByHandle 0x004951F0)
	typedef void * (__thiscall * ProjAddImpactFn)(void *, TESObjectREFR *, void *, void *, void *, UInt32, UInt32);
	static ProjAddImpactFn g_origMissileImpact = nullptr;
	static ProjAddImpactFn g_origArrowImpact   = nullptr;
	static volatile LONG g_projHookInstalled   = 0;

	bool DeflectActive(DWORD now);
	void NoteMagicAttacker(UInt32 id, DWORD now);
	void PlayBlockSound(bool parry, bool isPerfect);
	void EmitParryFX(bool isParry, bool isPerfect);
	void SendStaggerEvent(TESObjectREFR * victim, UInt32 attackerId, int tier);
	bool SendPlayerAnimEvent(const char * ev, const char * why);

	void * HandleProjectileParry(void * proj, TESObjectREFR * target, void * targetLoc, void * velocity, void * collidable, UInt32 material, UInt32 force, ProjAddImpactFn orig, bool isArrow)
	{
		if(proj && target && target->formID == 0x14 && g_cfg.parryEnabled && ModOn())
		{
			const DWORD now = GetTickCount();
			ParryCore::ParryTier tier = ParryTierActive(0x14, now);
			const bool deflecting = (!isArrow && DeflectActive(now));
			if(tier != ParryCore::kNone || deflecting)
			{
				const bool isPerfect = (tier == ParryCore::kPerfect);
				UInt32 shooterHandle = 0;
				__try { shooterHandle = *(UInt32 *)((UInt8 *)proj + 0xB8); } __except(EXCEPTION_EXECUTE_HANDLER) { shooterHandle = 0; }
				Actor * shooter = shooterHandle ? ActorFromHandle(shooterHandle) : nullptr;
				PlayBlockSound(true, isPerfect);
				EmitParryFX(true, isPerfect);
				if(shooter && shooter->formID != 0x14)
				{
					if(!isArrow && g_cfg.deflectRecast)
						NoteMagicAttacker(shooter->formID, now);
					if(tier != ParryCore::kNone && g_cfg.parryAttackerStagger && !isArrow)
						SendStaggerEvent((TESObjectREFR *)shooter, 0x14, 1);
				}
				static volatile LONG pl = 0;
				if(g_cfg.diag && InterlockedIncrement(&pl) <= 60)
					_MESSAGE("PROJ-PARRY [%s]: %s from %08X blocked (tier=%s deflect=%d)", isArrow ? "ARROW" : "MISSILE", isPerfect ? "PERFECT" : "PARRY", shooter ? shooter->formID : 0, ParryCore::TierName(tier), deflecting ? 1 : 0);
				return nullptr;
			}
		}
		return orig ? orig(proj, target, targetLoc, velocity, collidable, material, force) : nullptr;
	}

	void * __fastcall HookMissileImpact(void * self, void * edx, TESObjectREFR * target, void * targetLoc, void * velocity, void * collidable, UInt32 material, UInt32 force)
	{
		(void)edx;
		return HandleProjectileParry(self, target, targetLoc, velocity, collidable, material, force, g_origMissileImpact, false);
	}

	void * __fastcall HookArrowImpact(void * self, void * edx, TESObjectREFR * target, void * targetLoc, void * velocity, void * collidable, UInt32 material, UInt32 force)
	{
		(void)edx;
		return HandleProjectileParry(self, target, targetLoc, velocity, collidable, material, force, g_origArrowImpact, true);
	}

	void InstallProjectileHook()
	{
		if(InterlockedCompareExchange(&g_projHookInstalled, 1, 0) != 0) return;
		const uintptr_t missSlot  = 0x010D8DBC + 0xBD * 4;
		const uintptr_t arrowSlot = 0x010D702C + 0xBD * 4;
		__try
		{
			DWORD oldP = 0;
			if(VirtualProtect((void *)missSlot, 4, PAGE_EXECUTE_READWRITE, &oldP))
			{
				g_origMissileImpact = *(ProjAddImpactFn *)missSlot;
				*(void **)missSlot = (void *)&HookMissileImpact;
				VirtualProtect((void *)missSlot, 4, oldP, &oldP);
			}
			if(VirtualProtect((void *)arrowSlot, 4, PAGE_EXECUTE_READWRITE, &oldP))
			{
				g_origArrowImpact = *(ProjAddImpactFn *)arrowSlot;
				*(void **)arrowSlot = (void *)&HookArrowImpact;
				VirtualProtect((void *)arrowSlot, 4, oldP, &oldP);
			}
			_MESSAGE("projectile hook installed (Missile=%08X Arrow=%08X slot=0xBD)", (unsigned)(uintptr_t)g_origMissileImpact, (unsigned)(uintptr_t)g_origArrowImpact);
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			_MESSAGE("projectile hook FAILED (exception caught)");
		}
	}

	void InstallHitHook()
	{
		static bool done = false;
		if(done || !(g_cfg.fatalFlag || g_cfg.diag || (g_cfg.momEnabled && g_cfg.momDmgPct > 0.0f) || g_cfg.parryNoDamage)) return;
		static const UInt8 expect[11] = { 0x81, 0xEC, 0x5C, 0x02, 0x00, 0x00, 0x53, 0x55, 0x56, 0x8B, 0xF1 };
		UInt8 * target = (UInt8 *)kHitFuncAddr;
		unsigned char have[11];
		if(!ReadBytes(target, have, 11) || memcmp(have, expect, 11) != 0)
		{
			_MESSAGE("hit hook: NOT installed (unexpected bytes at %08X - another mod hooked it, or a different executable); executions will not be marked fatal", (unsigned)kHitFuncAddr);
			return;
		}
		UInt8 * tramp = (UInt8 *)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
		if(!tramp) { _MESSAGE("hit hook: VirtualAlloc failed"); return; }
		memcpy(tramp, target, 6);
		tramp[6] = 0xE9;
		*(UInt32 *)(tramp + 7) = (UInt32)(target + 6) - (UInt32)(tramp + 11);
		DWORD old = 0;
		if(!VirtualProtect(target, 6, PAGE_EXECUTE_READWRITE, &old)) { _MESSAGE("hit hook: VirtualProtect failed"); return; }
		g_origHit = (HitFn)tramp;
		target[0] = 0xE9;
		*(UInt32 *)(target + 1) = (UInt32)&HitHook - (UInt32)(target + 5);
		target[5] = 0x90;
		VirtualProtect(target, 6, old, &old);
		FlushInstructionCache(GetCurrentProcess(), target, 6);
		done = true;
		_MESSAGE("hit hook: installed at %08X (golpes letais marcados como fatais para o motor)", (unsigned)kHitFuncAddr);
	}

	// Chamar com o lock tomado.
	void Regen(PoiseState & st, DWORD now)
	{
		if(st.lockUntil)
		{
			if((LONG)(now - st.lockUntil) < 0) { st.lastTick = now; return; }	// staggerlock: sem regeneracao
			// v0.29.1: fim do lock: poise enche por inteiro (jogador e NPC) e fica protegido durante ProtectSeconds, para nao ficar preso em stagger lock
			const DWORD pm = (DWORD)((st.isPl ? g_cfg.lockProtectPlayer : g_cfg.lockProtectNpc) * 1000.0f);
			st.protUntil = st.lockUntil + pm;
			st.lockUntil = 0; st.cur = st.max; st.lastHit = now;
		}
		if(g_cfg.regenSeconds > 0.0f && st.cur < st.max)
		{
			DWORD from = st.lastHit + (DWORD)(g_cfg.regenDelay * 1000.0f);
			if(from < st.lastTick) from = st.lastTick;
			if(now > from)
			{
				st.cur += (st.max / g_cfg.regenSeconds) * (st.big ? g_cfg.bigPoiseRegen : 1.0f) * ((float)(now - from) / 1000.0f);
				if(st.cur > st.max) st.cur = st.max;
			}
		}
		st.lastTick = now;
	}

	// Chamar com o lock tomado. A postura baixa sozinha depois de uma pausa.
	void RegenPosture(PoiseState & st, DWORD now)
	{
		if(g_cfg.postureRegenSeconds > 0.0f && st.pCur > 0.0f && st.pMax > 0.0f && now >= st.bleedUntil)
		{
			DWORD from = st.pLastHit + (DWORD)(g_cfg.postureRegenDelay * 1000.0f);
			if(from < st.pTick) from = st.pTick;
			if(now > from)
			{
				st.pCur -= (st.pMax / g_cfg.postureRegenSeconds) * (st.big ? g_cfg.bigPostureRegen : 1.0f) * ((float)(now - from) / 1000.0f);
				if(st.pCur < 0.0f) st.pCur = 0.0f;
			}
		}
		st.pTick = now;
	}

	// Chamar com o lock tomado.
	PoiseState & FindOrCreate(UInt32 id, float maxPoise, float maxPosture, DWORD now, bool big = false)
	{
		StateMap::iterator it = g_states.find(id);
		if(it == g_states.end())
		{
			if(g_states.size() > 1500)
			{
				for(StateMap::iterator p = g_states.begin(); p != g_states.end(); )
				{
					if(now - p->second.lastTick > 180000) g_states.erase(p++);
					else ++p;
				}
			}
			PoiseState s;
			s.recoverFor = 0;
			s.isPl = (id == 0x14);
			s.cur = maxPoise; s.max = maxPoise; s.lastHit = 0; s.lastTick = now; s.immuneUntil = 0; s.lockUntil = 0; s.protUntil = 0; s.lethalUntil = 0; s.lethalFrom = 0; s.staggerUntil = 0;
			s.pCur = 0.0f; s.pMax = maxPosture; s.pLastHit = 0; s.pTick = now; s.bleedUntil = 0; s.bleedImmuneUntil = 0; s.lightUntil = 0; s.exhaustReadyAt = 0; s.exhaustUntil = 0; s.invulnUntil = 0; s.bossUsed = 0; s.lastExec = 0; s.gbUntil = 0; s.big = big; s.lockTier = 0; s.lockAtk = 0;
			it = g_states.insert(std::make_pair(id, s)).first;
		}
		else
		{
			it->second.max = maxPoise;
			if(it->second.cur > maxPoise) it->second.cur = maxPoise;
			it->second.pMax = maxPosture;
			if(it->second.pCur > maxPosture) it->second.pCur = maxPosture;
			it->second.big = big;
		}
		return it->second;
	}

	// ------------------------------------------------------------------ leitura do jogo (protegida)
	struct ActorStats
	{
		UInt32	id;
		float	mass;
		float	armor;
		float	unarmed;
		float	hp;
		float	hpMax;
		bool	alive;
		bool	isPlayer;
		bool	boss;
		int		level;
		float	raceMult;	// v0.29.16: multiplicador de poise da raca (orc...)
		int		cls;		// v0.32.0: classe do ator
	};

	// ---- v0.25.4: lista de bosses ([BossList] no INI, mesmo formato do TrueHUD: NPC=Plugin.esm:0xID, Race=..., NPCBlacklist=...)
	std::set<UInt32>	g_bossNpc, g_bossRace, g_bossNpcBL, g_bossLogged;
	bool				g_bossListLoaded = false;
	UInt32 ResolveFormRef(const char * line)
	{
		char buf[256];
		strncpy(buf, line, sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
		char * semi = strchr(buf, ';');
		if(semi) *semi = 0;
		char * colon = strrchr(buf, ':');
		if(!colon) return 0;
		*colon = 0;
		char * pl = buf;
		while(*pl == ' ' || *pl == '\t') pl++;
		for(char * e = pl + strlen(pl); e > pl && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
		const UInt32 id = (UInt32)strtoul(colon + 1, NULL, 0);
		if(!id || !*pl) return 0;
		DataHandler * dh = *((DataHandler **)0x012E2CB8);
		if(!dh) return 0;
		// procura o plugin na lista de carregados (sem DataHandler::LookupModByName, que nao esta ligado na DLL)
		const UInt32 n = dh->modList.loadedModCount;
		for(UInt32 i = 0; i < n && i < 0xFF; i++)
		{
			const ModInfo * mi = dh->modList.loadedMods[i];
			if(mi && _stricmp(mi->name, pl) == 0) return ((UInt32)i << 24) | (id & 0x00FFFFFF);
		}
		return 0;
	}
	void LoadBossList()
	{
		g_bossNpc.clear(); g_bossRace.clear(); g_bossNpcBL.clear();
		FILE * f = fopen(g_iniPath, "r");
		if(!f) { g_bossListLoaded = true; return; }
		char ln[512];
		bool inSec = false;
		int nN = 0, nR = 0, nB = 0;
		while(fgets(ln, sizeof(ln), f))
		{
			char * t = ln;
			while(*t == ' ' || *t == '\t') t++;
			if(*t == '[') { inSec = (_strnicmp(t, "[BossList]", 10) == 0); continue; }
			if(!inSec || *t == ';' || *t == '#' || *t == '\r' || *t == '\n' || !*t) continue;
			char * eq = strchr(t, '=');
			if(!eq) continue;
			*eq = 0;
			for(char * e = t + strlen(t); e > t && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
			const UInt32 fid = ResolveFormRef(eq + 1);
			if(!fid) continue;
			if(_stricmp(t, "NPC") == 0) { g_bossNpc.insert(fid); nN++; }
			else if(_stricmp(t, "Race") == 0) { g_bossRace.insert(fid); nR++; }
			else if(_stricmp(t, "NPCBlacklist") == 0) { g_bossNpcBL.insert(fid); nB++; }
		}
		fclose(f);
		g_bossListLoaded = true;
		_MESSAGE("boss list loaded: %d NPCs, %d races, %d blacklisted", nN, nR, nB);
	}
	// Boss = NPC da lista (NPC= / Race=), exceto lista negra. Opcional: regra de nivel (UseLevelRule).
	bool IsBossActor(Actor * a)
	{
		__try
		{
			if(!g_cfg.bossEnabled || !a || a->formID == 0x14) return false;
			if(a->flags1 & Actor::kFlags_IsPlayerTeammate) return false;
			TESForm * b = a->baseForm;
			if(!b || b->formType != kFormType_NPC) return false;
			const char * why = NULL;
			Lock();
			if(!g_bossListLoaded) LoadBossList();
			if(g_bossNpcBL.count(b->formID)) { Unlock(); return false; }
			if(g_bossNpc.count(b->formID)) why = "NPC list";
			else if(a->race && g_bossRace.count(a->race->formID)) why = "race list";
			Unlock();
			if(!why && g_cfg.bossLevelRule)
			{
				Actor * pl = (Actor *)Engine::Player();
				if(pl && (int)CALL_MEMBER_FN(a, GetLevel)() >= (int)CALL_MEMBER_FN(pl, GetLevel)() + g_cfg.bossLevelMargin) why = "level rule";
			}
			if(!why) return false;
			Lock();
			const bool first = g_bossLogged.insert(a->formID).second && g_bossLogged.size() <= 60;
			Unlock();
			if(first) _MESSAGE("boss: %08X (base %08X) via %s", a->formID, b->formID, why);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	// ---- v0.27.0: cache dos stats por ator. O que quase nao muda (massa, desarmado, vida maxima, armadura, nivel, boss) e lido
	// do jogo uma vez e reutilizado durante 1 s; a vida atual e o estado de vida continuam a ser lidos sempre.
	struct StatCache { DWORD at; LONG gen; float mass, unarmed, armor, hpMax; int level; bool boss; float raceMult; int cls; };
	std::map<UInt32, StatCache> g_statCache;
	volatile LONG g_statGen = 1;
	volatile LONG g_statHits = 0, g_statMiss = 0, g_wtHits = 0, g_wtMiss = 0, g_srcHits = 0;
	const DWORD kStatTtlMs = 1000;
	bool StatCacheGet(UInt32 id, DWORD now, StatCache * out)
	{
		bool ok = false;
		Lock();
		std::map<UInt32, StatCache>::iterator it = g_statCache.find(id);
		if(it != g_statCache.end() && it->second.gen == g_statGen && (DWORD)(now - it->second.at) < kStatTtlMs) { *out = it->second; ok = true; }
		Unlock();
		return ok;
	}
	void StatCachePut(UInt32 id, const StatCache & c)
	{
		Lock();
		if(g_statCache.size() > 1500) g_statCache.clear();
		g_statCache[id] = c;
		Unlock();
	}
	void StatCacheClear()
	{
		Lock();
		g_statCache.clear();
		Unlock();
	}
	// v0.32.0: classe do ator pelo nome da raca (como ja se faz com o orc) e, em ultimo caso, pela massa. Sem objetos com destrutor.
	bool NameHas(const char * low, const char * w) { return strstr(low, w) != NULL; }
	int ClassifyRaceName(const char * rn, float mass)
	{
		if(!rn || !*rn) return (mass >= g_cfg.giantMass) ? 4 : 0;
		char low[64]; strncpy_s(low, sizeof(low), rn, _TRUNCATE); _strlwr_s(low, sizeof(low));
		if(NameHas(low, "dragon")) return 5;
		if(NameHas(low, "troll") || NameHas(low, "giant") || NameHas(low, "mammoth") || NameHas(low, "ogre") || NameHas(low, "lurker") || NameHas(low, "gigante")) return 4;
		if(NameHas(low, "draugr") || NameHas(low, "skeleton") || NameHas(low, "ghost") || NameHas(low, "wraith") || NameHas(low, "undead") || NameHas(low, "zombie") || NameHas(low, "vampire")) return 1;
		if(NameHas(low, "dwarven") || NameHas(low, "centurion") || NameHas(low, "sphere") || NameHas(low, "gargoyle")) return 6;
		if(NameHas(low, "atronach") || NameHas(low, "daedr") || NameHas(low, "dremora") || NameHas(low, "seeker") || NameHas(low, "spriggan")) return 7;
		if(NameHas(low, "spider") || NameHas(low, "skeever") || NameHas(low, "rabbit") || NameHas(low, "fox") || NameHas(low, "chicken") || NameHas(low, "mudcrab") ||
		   NameHas(low, "hopper") || NameHas(low, "slaughterfish") || NameHas(low, "chaurus") || NameHas(low, "goat") || NameHas(low, "hare") || NameHas(low, "dog")) return 2;
		if(NameHas(low, "wolf") || NameHas(low, "bear") || NameHas(low, "sabre") || NameHas(low, "saber") || NameHas(low, "horker") || NameHas(low, "deer") || NameHas(low, "elk") ||
		   NameHas(low, "cow") || NameHas(low, "horse") || NameHas(low, "netch") || NameHas(low, "hagraven") || NameHas(low, "werewolf") || NameHas(low, "werebear") || NameHas(low, "hound")) return 3;
		return (mass >= g_cfg.giantMass) ? 4 : 0;
	}
	// Sem objetos com destrutor: pode usar __try.
	bool ReadActorStats(Actor * a, ActorStats * out)
	{
		__try
		{
			out->id = a->formID;
			out->isPlayer = (a->formID == 0x14);
			StatCache c;
			const DWORD now = GetTickCount();
			if(g_cfg.statCache && StatCacheGet(out->id, now, &c))
			{
				if(g_cfg.diag) InterlockedIncrement(&g_statHits);
			}
			else
			{
				float mass = 1.0f, unarmed = 0.0f;
				c.raceMult = 1.0f; c.cls = 0;
				TESRace * race = a->race;
				if(race && race->formType == kFormType_Race)
				{
					mass = race->data.mass;
					unarmed = race->data.unarmedDamage;
					const char * rn = race->fullName.name.data;
					if(rn && g_cfg.orcPoiseMult > 0.0f)
					{
						char low[64]; strncpy_s(low, sizeof(low), rn, _TRUNCATE); _strlwr_s(low, sizeof(low));
						if(strstr(low, "orc") || strstr(low, "orsimer")) c.raceMult = g_cfg.orcPoiseMult;
					}
					c.cls = ClassifyRaceName(rn, race->data.mass);
				}
				c.mass = (mass > 0.0f && mass < 10000.0f) ? mass : 1.0f;
				c.unarmed = (unarmed > 0.0f && unarmed < 10000.0f) ? unarmed : 0.0f;
				c.armor = a->actorValueOwner.GetCurrent((UInt32)g_cfg.armorAV);
				if(!(c.armor >= 0.0f && c.armor < 100000.0f)) c.armor = 0.0f;
				c.hpMax = a->actorValueOwner.GetMaximum(24);
				if(!(c.hpMax > 0.0f && c.hpMax < 100000.0f)) c.hpMax = 100.0f;
				c.boss = IsBossActor(a);
				c.level = 1;
				if(a->baseForm && a->baseForm->formType == kFormType_NPC) { const int lv = (int)CALL_MEMBER_FN(a, GetLevel)(); if(lv > 0 && lv < 1000) c.level = lv; }
				c.at = now; c.gen = g_statGen;
				if(g_cfg.statCache) { StatCachePut(out->id, c); if(g_cfg.diag) InterlockedIncrement(&g_statMiss); }
			}
			out->mass = c.mass; out->unarmed = c.unarmed; out->armor = c.armor; out->hpMax = c.hpMax;
			out->boss = c.boss; out->level = c.level; out->raceMult = c.raceMult; out->cls = c.cls;
			out->hp = a->actorValueOwner.GetCurrent(24);		// 24 = Health (sempre ao vivo)
			if(!(out->hp >= 0.0f && out->hp <= out->hpMax * 4.0f)) out->hp = out->hpMax;
			out->alive = (Engine::LifeState(a) == 0);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	volatile float g_wornScore = -1.0f;	// pontuacao por peca (Papyrus): corpo .45, cabeca/maos/pes .15, escudo .10; leve .5, pesada 1, roupa 0
	volatile DWORD g_lastActTick = 0;	// ultima acao nossa (diagnostico de travadas)
	const char * volatile g_lastActLabel = "none";
	volatile float g_wornWeight = -1.0f;	// peso das pecas vestidas pelo jogador (Papyrus); -1 = desconhecido
	// Classe de defesa: 1 roupa, 2 armadura leve/media, 3 pesada. O jogador pelo peso vestido, os outros pelo valor da armadura.
	int ArmorClass(float armor, bool isPlayer = false)
	{
		if(isPlayer && g_cfg.wornMode == 1 && g_wornScore >= 0.0f)
		{
			if(g_wornScore >= g_cfg.wornScoreHeavy) return 3;
			if(g_wornScore >= g_cfg.wornScoreMid) return 2;
			return 1;
		}
		if(isPlayer && g_wornWeight >= 0.0f)
		{
			if(g_wornWeight >= g_cfg.wornWeightHeavy) return 3;
			if(g_wornWeight >= g_cfg.wornWeightMid) return 2;
			return 1;
		}
		if(armor >= g_cfg.armorClassHeavy) return 3;
		if(armor >= g_cfg.armorClassMid) return 2;
		return 1;
	}
	// ---- v0.28.0: o equipamento do jogador e lido pela DLL (antes eram cerca de 18 chamadas de Papyrus por ciclo e outras tantas por golpe).
	// Mesma regra de antes: peso = soma das pecas de corpo, cabeca, maos e pes; pontuacao por peca (corpo .45, cabeca/maos/pes .15, escudo .10; leve .5, pesada 1, roupa 0).
	volatile DWORD g_wornScanAt = 0;
	void SetWornState(float weight, float score, bool shield)
	{
		const float oldS = g_wornScore, oldW = g_wornWeight;
		g_wornScore = score; g_wornWeight = weight; g_leftType = shield ? 10 : 0;
		if(oldS < 0.0f || score > oldS + 0.02f || score < oldS - 0.02f || oldW < 0.0f || weight > oldW + 0.5f || weight < oldW - 0.5f)
			_MESSAGE("worn armor: weight %.1f, score %.2f, shield %d -> player defense class %d (weight limits %.0f/%.0f, score limits %.2f/%.2f, mode %d)", weight, score, shield ? 1 : 0, ArmorClass(0.0f, true), g_cfg.wornWeightMid, g_cfg.wornWeightHeavy, g_cfg.wornScoreMid, g_cfg.wornScoreHeavy, g_cfg.wornMode);
	}
	// Sem objetos com destrutor: pode usar __try.
	bool ScanPlayerWorn(float * outWeight, float * outScore, bool * outShield)
	{
		__try
		{
			PlayerCharacter * pl = Engine::Player();
			if(!pl) return false;
			Actor * a = (Actor *)pl;
			bool shield = false;
			if(a->processManager)
			{
				TESForm * lh = a->processManager->equippedObject[ActorProcessManager::kEquippedHand_Left];
				if(lh && lh->formType == kFormType_Armor) shield = true;
			}
			TESObjectARMO * worn[48];
			int nw = 0;
			ExtraContainerChanges * cc = NULL;
			if(a->extraData.HasType(kExtraData_ContainerChanges))
			{
				for(BSExtraData * x = a->extraData.m_data; x; x = x->next)
					if(x->GetType() == kExtraData_ContainerChanges) { cc = (ExtraContainerChanges *)x; break; }
			}
			if(cc && cc->data && cc->data->objList)
			{
				for(EntryDataList::Iterator it = cc->data->objList->Begin(); !it.End() && nw < 48; ++it)
				{
					InventoryEntryData * e = it.Get();
					if(!e || !e->extendDataList || !e->type || e->type->formType != kFormType_Armor) continue;
					for(ExtendDataList::Iterator xi = e->extendDataList->Begin(); !xi.End(); ++xi)
					{
						BaseExtraList * bx = xi.Get();
						if(bx && (bx->HasType(kExtraData_Worn) || bx->HasType(kExtraData_WornLeft))) { worn[nw++] = (TESObjectARMO *)e->type; break; }
					}
				}
			}
			static const UInt32 masks[5] = { 4, 1, 8, 128, 512 };
			static const float pieceWeight[5] = { 0.45f, 0.15f, 0.15f, 0.15f, 0.10f };
			float ww = 0.0f, sc = 0.0f;
			for(int m = 0; m < 5; m++)
			{
				TESObjectARMO * f = NULL;
				for(int i = 0; i < nw; i++) if((worn[i]->bipedObject.data.parts & masks[m]) != 0) { f = worn[i]; break; }
				if(!f) continue;
				if(m < 4) ww += f->weight.weight;
				const UInt32 wc = f->bipedObject.data.weightClass;
				sc += pieceWeight[m] * ((wc == 1) ? 1.0f : (wc == 0) ? 0.5f : 0.0f);
			}
			*outWeight = ww; *outScore = sc; *outShield = shield;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}
	// No maximo uma leitura a cada 400 ms (chamado pelo ciclo do Papyrus e quando o jogador leva um golpe).
	void RefreshWornFromGame(DWORD now)
	{
		if(!g_cfg.nativeEquip) return;
		if(g_wornScanAt && (DWORD)(now - g_wornScanAt) < 400) return;
		g_wornScanAt = now;
		float w = 0.0f, sc = 0.0f; bool sh = false;
		if(ScanPlayerWorn(&w, &sc, &sh)) SetWornState(w, sc, sh);
	}

	float ComputeMax(const ActorStats & s)
	{
		float m = s.mass * g_cfg.massMult + s.armor * g_cfg.armorFrac + (float)s.level * g_cfg.levelPoise;
		{
			const int ac = ArmorClass(s.armor, s.isPlayer);
			m *= 1.0f + (float)(ac - 1) * g_cfg.classPoiseStep;
			if(ac >= 1 && ac <= 3 && g_cfg.classPoiseMult[ac] > 0.0f) m *= g_cfg.classPoiseMult[ac];	// v0.29.16: buff por classe (roupa e pele quebravam num golpe)
			if(s.raceMult > 0.0f) m *= s.raceMult;
		}
		if(m < g_cfg.minPoise) m = g_cfg.minPoise;
		m *= s.isPlayer ? g_cfg.poiseMaxScalePlayer : g_cfg.poiseMaxScaleNpc;
		if(!s.isPlayer && s.cls >= 0 && s.cls < 8) m *= g_cfg.clsPoise[s.cls];
		if(!s.isPlayer && s.boss) m *= g_cfg.bossPoiseMult;
		if(!s.isPlayer && s.mass >= g_cfg.giantMass) m *= g_cfg.bigPoiseMult;
		return (m < 5.0f) ? 5.0f : m;
	}

	// Postura maxima: base + vida maxima (cresce com o nivel) + armadura, vezes a dificuldade.
	float ComputeMaxPosture(const ActorStats & s)
	{
		float m = g_cfg.postureBase + s.hpMax * g_cfg.postureHealthFrac + s.armor * g_cfg.postureArmorFrac;
		m *= s.isPlayer ? g_cfg.postureScalePlayer : g_cfg.postureScaleNpc;
		m *= (g_cfg.postureDifficulty > 0.05f) ? g_cfg.postureDifficulty : 0.05f;	// dificuldade maior = postura maior
		if(!s.isPlayer && s.cls >= 0 && s.cls < 8) m *= g_cfg.clsPosture[s.cls];
		if(!s.isPlayer && s.boss) m *= g_cfg.bossPostureMult;
		if(!s.isPlayer && s.mass >= g_cfg.giantMass) m *= g_cfg.bigPostureMult;
		return (m < 10.0f) ? 10.0f : m;
	}

	struct HitInfo
	{
		TESObjectREFR *	victimRef;
		UInt32			attackerId;
		ActorStats		victim;
		ActorStats		attacker;
		bool			attackerIsActor;
		Actor *			attackerActor;
		bool			ownSpell;
		UInt32			flags;
		UInt32			sourceId;
		UInt32			projId;
		int				sourceKind;		// 0 = nenhuma, 1 = arma, 2 = feitico/outra coisa
		float			weaponWeight;
		float			weaponStagger;
		int				weaponType;
		float			weaponBase;		// v0.27.0: dano de poise base da arma (peso x fator + base do tipo), da tabela
		float			weaponSf;		// fator de stagger da arma (1 + stagger x fator)
		int				weaponCls0;		// classe de ataque da arma (1-3) sem golpe forte/bash
	};

	// ---- v0.27.0: tabela de armas pre-calculada. Montada uma vez ao carregar os dados (e de novo so quando o INI muda) a partir da lista
	// de armas do jogo; cada golpe faz uma procura binaria em vez de LookupFormByID + leituras + contas. Armas fora da lista (criadas
	// em jogo, por exemplo encantadas) usam a mesma funcao MakeWeaponRow na hora, por isso o resultado e sempre o mesmo.
	struct WeaponRow { UInt32 id; int type; int cls0; float weight, stagger, poiseBase, staggerFactor; };
	struct WeaponTable { int n; int cap; WeaponRow * rows; };
	WeaponTable			g_wtBuf[2] = { { 0, 0, NULL }, { 0, 0, NULL } };
	WeaponTable * volatile	g_wt = NULL;
	int					g_wtNext = 0;
	int					g_wtLoggedN = -1;

	void MakeWeaponRow(UInt32 id, TESObjectWEAP * w, WeaponRow * r)
	{
		r->id = id;
		r->weight = w->weight.weight;
		r->stagger = w->stagger();
		r->type = (int)w->type();
		int t = r->type;
		if(t < 0 || t > 9) t = 1;
		r->poiseBase = r->weight * g_cfg.weightMult + g_cfg.typeBase[t];
		r->staggerFactor = (r->stagger > 0.0f) ? (1.0f + r->stagger * g_cfg.staggerStatMult) : 1.0f;
		int c;
		const int ty = r->type;
		if(ty == 0 || ty == 2) c = 1;
		else if(ty == 5 || ty == 6) c = 3;
		else if(r->weight < g_cfg.lightWeightMax) c = 1;
		else if(r->weight < g_cfg.midWeightMax) c = 2;
		else c = 3;
		r->cls0 = c;
	}
	int WeaponRowCmp(const void * a, const void * b)
	{
		const UInt32 x = ((const WeaponRow *)a)->id;
		const UInt32 y = ((const WeaponRow *)b)->id;
		return (x < y) ? -1 : (x > y) ? 1 : 0;
	}
	int CollectWeapons(DataHandler * dh, WeaponRow * rows, int cap)
	{
		int k = 0;
		__try
		{
			for(UInt32 i = 0; i < dh->weapons.count && k < cap; i++)
			{
				TESObjectWEAP * w = dh->weapons.arr.entries[i];
				if(!w || w->formType != kFormType_Weapon || !w->formID) continue;
				MakeWeaponRow(w->formID, w, &rows[k]);
				k++;
			}
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { }
		return k;
	}
	void BuildWeaponTable()
	{
		if(!g_cfg.tableCache) return;
		DataHandler * dh = *((DataHandler **)0x012E2CB8);
		if(!dh) return;
		const int n = (int)dh->weapons.count;
		if(n <= 0 || n > 200000) return;
		WeaponTable & t = g_wtBuf[g_wtNext];		// o buffer que nao esta publicado
		if(!t.rows || t.cap < n)
		{
			free(t.rows);
			t.rows = (WeaponRow *)malloc(sizeof(WeaponRow) * (size_t)n);
			t.cap = t.rows ? n : 0;
			t.n = 0;
			if(!t.rows) return;
		}
		const int k = CollectWeapons(dh, t.rows, t.cap);
		qsort(t.rows, (size_t)k, sizeof(WeaponRow), WeaponRowCmp);
		t.n = k;
		g_wt = &t;
		g_wtNext ^= 1;
		if(g_wtLoggedN != k) { g_wtLoggedN = k; _MESSAGE("weapon table: %d weapons precomputed (poise base, stagger factor, attack class)", k); }
	}
	const WeaponRow * FindWeaponRow(UInt32 id)
	{
		WeaponTable * t = g_wt;
		if(!t || t->n <= 0) return NULL;
		int lo = 0, hi = t->n - 1;
		while(lo <= hi)
		{
			const int mid = (lo + hi) >> 1;
			const UInt32 v = t->rows[mid].id;
			if(v == id) return &t->rows[mid];
			if(v < id) lo = mid + 1; else hi = mid - 1;
		}
		return NULL;
	}
	// Origens que nao sao armas (feiticos, etc.): 1 = outra coisa, bit 2 = feitico proprio do NahIDWin. Guardado para nao procurar o formulario a cada golpe.
	std::map<UInt32, unsigned char> g_srcKind;
	unsigned char SourceKindGet(UInt32 id)
	{
		unsigned char v = 0;
		Lock();
		std::map<UInt32, unsigned char>::iterator it = g_srcKind.find(id);
		if(it != g_srcKind.end()) v = it->second;
		Unlock();
		return v;
	}
	void SourceKindPut(UInt32 id, unsigned char v)
	{
		Lock();
		if(g_srcKind.size() > 3000) g_srcKind.clear();
		g_srcKind[id] = v;
		Unlock();
	}



	bool ReadHit(TESHitEvent * evn, HitInfo * h)
	{
		__try
		{
			memset(h, 0, sizeof(HitInfo));
			TESObjectREFR * target = evn->target;
			TESObjectREFR * caster = evn->caster;
			if(!target || target->formType != kFormType_Character) return false;
			h->victimRef = target;
			if(!ReadActorStats((Actor *)target, &h->victim)) return false;

			if(caster)
			{
				h->attackerId = caster->formID;
				if(caster->formType == kFormType_Character)
				{
					h->attackerIsActor = ReadActorStats((Actor *)caster, &h->attacker);
					h->attackerActor = (Actor *)caster;
				}
			}
			h->flags = evn->flags;
			h->sourceId = evn->sourceFormID;
			h->projId = evn->projectileFormID;
			if(h->sourceId)
			{
				WeaponRow tmp;
				const WeaponRow * r = NULL;
				unsigned char sk = 0;
				if(g_cfg.tableCache)
				{
					r = FindWeaponRow(h->sourceId);
					if(r) { tmp = *r; r = &tmp; if(g_cfg.diag) InterlockedIncrement(&g_wtHits); }
					else
					{
						sk = SourceKindGet(h->sourceId);
						if(sk && g_cfg.diag) InterlockedIncrement(&g_srcHits);
					}
				}
				if(!r && !sk)
				{
					if(g_cfg.diag) InterlockedIncrement(&g_wtMiss);
					TESForm * form = LookupFormByID(h->sourceId);
					if(form)
					{
						if(form->formType == kFormType_Weapon) { MakeWeaponRow(h->sourceId, (TESObjectWEAP *)form, &tmp); r = &tmp; }
						else
						{
							sk = 1;
							if(form->formType == kFormType_Spell)
							{
								TESFullName * fn = DYNAMIC_CAST(form, TESForm, TESFullName);
								if(fn && fn->name.data && strncmp(fn->name.data, "NahIDWin", 8) == 0) sk |= 2;
							}
							if(g_cfg.tableCache) SourceKindPut(h->sourceId, sk);
						}
					}
				}
				if(r)
				{
					h->sourceKind = 1;
					h->weaponWeight = r->weight;
					h->weaponStagger = r->stagger;
					h->weaponType = r->type;
					h->weaponBase = r->poiseBase;
					h->weaponSf = r->staggerFactor;
					h->weaponCls0 = r->cls0;
				}
				else if(sk)
				{
					h->sourceKind = 2;
					if(g_cfg.ignoreOwnSpells && (sk & 2)) h->ownSpell = true;
				}
			}
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// Le a funcao na posicao "slot" da tabela do sub-objeto holder (0 se falhar).
	void * ReadVtblSlot(void * holder, int slot)
	{
		__try
		{
			void ** vtbl = *(void ***)holder;
			if(!vtbl) return NULL;
			return vtbl[slot];
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return NULL;
		}
	}

	bool ReadBytes(void * p, unsigned char * out, int n)
	{
		__try
		{
			memcpy(out, p, (size_t)n);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool SafeCreateHandle(TESObjectREFR * ref, UInt32 * out)
	{
		__try
		{
			*out = 0;
			CreateRefHandleByREFR(out, ref);
			return (*out != 0);
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool SafeSend(EventDispatcher<PoiseModEvent> * d, PoiseModEvent * evn)
	{
		__try
		{
			d->SendEvent(evn);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// ---- escudo de stagger (furia): filtra os pedidos de reacao a golpe enviados ao grafo de animacao
	volatile LONG	g_shieldBlocked = 0;
	volatile LONG	g_livesUsed = 0;		// vidas extra gastas desde o ultimo sono
	volatile LONG	g_lifePending = 0;
	DWORD			g_invulnUntil = 0;
	LONG			g_essSent = -1;
	DWORD			g_essLast = 0;
	std::set<UInt32> g_bossMarked;
	struct RecentAtk { UInt32 id; DWORD tick; };
	RecentAtk		g_recentAtk[4];
	volatile LONG	g_ownNotify = 0;		// 1 = chamada vinda do proprio mod (nunca filtrar)
	void EnsureNotifyHook(TESObjectREFR * ref);
	void EmitParryFX(bool isParry, bool isPerfect);
	void PlayerBlockReact(const char * why, bool isPerfect);
	bool CallNotify(void * holder, void * fn, const BSFixedString * name, bool * result)
	{
		__try
		{
			typedef bool (__thiscall * NotifyFn)(void *, const BSFixedString *);
			InterlockedExchange(&g_ownNotify, 1);
			*result = ((NotifyFn)fn)(holder, name);
			InterlockedExchange(&g_ownNotify, 0);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			InterlockedExchange(&g_ownNotify, 0);
			return false;
		}
	}


	volatile DWORD	g_ownAnimUntil = 0;		// o mod esta a enviar a animacao de bleedout/stagger: o escudo nao a filtra

	// Estamina (valor de ator 26): escreve e verifica. Sem objetos com destrutor.
	bool AddStamina(Actor * a, float delta, float * oldv, float * newv)
	{
		__try
		{
			const float cur = a->actorValueOwner.GetCurrent(26);
			float nv = cur + delta;
			if(nv < 0.0f) nv = 0.0f;
			a->actorValueOwner.SetCurrent(26, nv);
			*oldv = cur;
			*newv = a->actorValueOwner.GetCurrent(26);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// Restaura (delta > 0) ou ataca (delta < 0) um valor de ator pelo caminho do proprio jogo
	// (ActorValueOwner posicao 6, modificador 2 = dano), o mesmo que o Papyrus DamageActorValue / RestoreActorValue.
	void RestoreAV(Actor * a, UInt32 av, float delta)
	{
		__try
		{
			UInt32 bits;
			memcpy(&bits, &delta, sizeof(bits));
			a->actorValueOwner.Unk_06(2, av, bits);
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	bool ReadAV(Actor * a, UInt32 av, float * cur, float * mx)
	{
		__try
		{
			*cur = a->actorValueOwner.GetCurrent(av);
			*mx = a->actorValueOwner.GetMaximum(av);
			return (*mx > 0.0f && *mx < 100000.0f && *cur >= -100000.0f);
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool			g_stamBroken = false;
	bool			g_dataLoaded = false;
	volatile DWORD	g_settleUntil = 0;	// v0.30.0: depois de carregar um save o mod espera um pouco antes de agir
	void OnConfigLoaded()
	{
		InterlockedIncrement(&g_statGen);	// os stats em cache dependem do INI (armorAV, boss)
		if(g_dataLoaded) BuildWeaponTable();	// os valores da tabela dependem do INI
	}
	volatile LONG	g_stamHits = 0;

	// ------------------------------------------------------------------ TrueHUD
	THUD::IVTrueHUD1 *	g_hud = NULL;
	bool				g_hudTried = false;

	// TrueHUD: Modo 1 = postura, 2 = poise. As duas barras mostram o que RESTA (decrescem ate 0 = quebra).
	float HudGetMax(Actor * a)
	{
		ActorStats s;
		if(!a || !ReadActorStats(a, &s)) return 1.0f;
		return (g_cfg.trueHudMode == 1) ? ComputeMaxPosture(s) : ComputeMax(s);
	}
	float HudGetCur(Actor * a)
	{
		ActorStats s;
		if(!a || !ReadActorStats(a, &s)) return 0.0f;
		const float mx = ComputeMax(s), mp = ComputeMaxPosture(s);
		const bool post = (g_cfg.trueHudMode == 1);
		if((s.isPlayer && !g_cfg.applyPlayer) || (!s.isPlayer && !g_cfg.applyNPCs)) return post ? mp : mx;
		const DWORD now = GetTickCount();
		float cur;
		Lock();
		{
			PoiseState & st = FindOrCreate(s.id, mx, mp, now, !s.isPlayer && s.mass >= g_cfg.giantMass);
			Regen(st, now);
			RegenPosture(st, now);
			if(post)
			{
				cur = st.pMax - st.pCur;
				if(cur < 0.0f) cur = 0.0f;
			}
			else cur = st.cur;
		}
		Unlock();
		return cur;
	}

	void TryHud()
	{
		if(g_hud || g_hudTried || g_cfg.trueHudMode == 0) return;
		HMODULE mod = GetModuleHandleA("TrueHUD.dll");
		if(!mod) { _MESSAGE("TrueHUD: TrueHUD.dll is not loaded - no poise bars (the poise still works)"); return; }
		g_hudTried = true;
		typedef void * (__cdecl * RequestFn)(unsigned char);
		RequestFn req = (RequestFn)GetProcAddress(mod, "RequestPluginAPI");
		if(!req) { _MESSAGE("TrueHUD: RequestPluginAPI not found"); return; }
		THUD::IVTrueHUD1 * api = (THUD::IVTrueHUD1 *)req(0);	// 0 = interface V1
		if(!api) { _MESSAGE("TrueHUD: the API request returned nothing"); return; }

		THUD::APIResult r1 = api->RequestSpecialResourceBarsControl(g_pluginHandle);
		_MESSAGE("TrueHUD: RequestSpecialResourceBarsControl -> %d (0 ok, 3 already given, 4 taken by another mod)", (int)r1);
		if(r1 != THUD::kOK && r1 != THUD::kAlreadyGiven) return;

		THUD::APIResult r2 = api->RegisterSpecialResourceFunctions(g_pluginHandle,
			THUD::SpecialResourceCallback(&HudGetCur), THUD::SpecialResourceCallback(&HudGetMax), true, true);
		_MESSAGE("TrueHUD: RegisterSpecialResourceFunctions -> %d", (int)r2);
		if(r2 == THUD::kOK || r2 == THUD::kAlreadyGiven)
		{
			g_hud = api;
			_MESSAGE("TrueHUD: poise bars registered (turn on 'special bars' in the TrueHUD menu if you do not see them)");
		}
	}

	void HudFlash(TESObjectREFR * ref)
	{
		if(!g_hud || !g_cfg.hudFlash) return;
		UInt32 handle = 0;
		if(!SafeCreateHandle(ref, &handle)) return;
		g_hud->FlashActorSpecialBar(g_pluginHandle, handle, true);
	}

	// ------------------------------------------------------------------ stagger
	bool NativeStagger(TESObjectREFR * ref)
	{
		BSFixedString name(g_cfg.nativeEvent);
		void * holder = (UInt8 *)ref + 0x20;	// sub-objeto IAnimationGraphManagerHolder do TESObjectREFR
		void * fn = ReadVtblSlot(holder, g_cfg.nativeSlot);
		if(!fn) { _MESSAGE("native stagger: could not read slot %d", g_cfg.nativeSlot); return false; }
		_MESSAGE("native stagger: calling slot %d (function %08X) on %08X with '%s'", g_cfg.nativeSlot, (unsigned)reinterpret_cast<UInt32>(fn), ref->formID, g_cfg.nativeEvent);
		bool result = false;
		const bool ok = CallNotify(holder, fn, &name, &result);
		_MESSAGE("native stagger: %s (returned %d)", ok ? "call finished" : "CRASHED inside the call (caught)", result ? 1 : 0);
		return ok && result;
	}
	// v0.25: with the NahIDWin Behavior mod installed (POISE-style states) the stagger is one event per tier and direction.
	// tier 1 small, 2 medium, 3 large, 4 largest. The *_fwd event is used when the hit comes from behind (the victim falls forward).
	bool HitFromBehind(TESObjectREFR * v, TESObjectREFR * a)
	{
		if(!v || !a) return false;
		const float dx = a->pos.x - v->pos.x, dy = a->pos.y - v->pos.y;
		if(dx * dx + dy * dy < 1.0f) return false;
		float ang = atan2f(dx, dy) - v->rot.z;
		while(ang > 3.14159265f) ang -= 6.2831853f;
		while(ang < -3.14159265f) ang += 6.2831853f;
		return fabsf(ang) > 1.5707963f;
	}
	bool NoFall(TESObjectREFR * ref);
	bool NativeStaggerSize(TESObjectREFR * ref, int tier, TESObjectREFR * attacker);
	bool NativeStaggerTier(TESObjectREFR * ref, int tier, TESObjectREFR * attacker)
	{
		if(!g_cfg.behavior || tier < 1 || tier > 5) return NativeStagger(ref);
		return NativeStaggerSize(ref, g_cfg.animTier[tier], attacker);
	}
	// v0.29.18: tamanho directo da animacao (1 pequena, 2 media, 3 grande, 4 maxima)
	bool NativeStaggerSize(TESObjectREFR * ref, int tier, TESObjectREFR * attacker)
	{
		if(!g_cfg.behavior || tier < 1 || tier > 4) return NativeStagger(ref);
		if(tier > g_cfg.noFallMax && ref && ref->formID != 0x14 && NoFall(ref)) tier = g_cfg.noFallMax;	// v0.29.16: gigantes/Draugr/Falmer/espectros nunca passam do limite
		static const char * const base[5] = { "", "poise_small_start", "poise_med_start", "poise_large_start", "poise_largest_start" };
		char ev[48];
		_snprintf_s(ev, sizeof(ev), _TRUNCATE, "%s%s", base[tier], HitFromBehind(ref, attacker) ? "_fwd" : "");
		ev[sizeof(ev) - 1] = 0;
		BSFixedString name(ev);
		void * holder = (UInt8 *)ref + 0x20;
		void * fn = ReadVtblSlot(holder, g_cfg.nativeSlot);
		if(!fn) return false;
		bool result = false;
		const bool ok = CallNotify(holder, fn, &name, &result);
		static volatile LONG tl = 0;
		if(g_cfg.diag && InterlockedIncrement(&tl) <= 60) _MESSAGE("behavior stagger: '%s' on %08X (%s, returned %d)", ev, ref->formID, ok ? "ok" : "CRASHED inside the call (caught)", result ? 1 : 0);
		return ok && result;
	}
	// Staggerlock: o stagger pesado repete-se enquanto dura o lock, e repete-se logo se o grafo o recusar.
	struct LockJob { DWORD nextAt; int fails; int tier; UInt32 atk; };
	std::map<UInt32, LockJob> g_lockJobs;
	void AddLockJob(UInt32 id, DWORD now, DWORD delay)
	{
		Lock();
		std::map<UInt32, LockJob>::iterator it = g_lockJobs.find(id);
		if(it == g_lockJobs.end()) { LockJob j; j.nextAt = now + delay; j.fails = 0; j.tier = 0; j.atk = 0; if(g_lockJobs.size() > 64) g_lockJobs.clear(); g_lockJobs[id] = j; }
		else it->second.nextAt = now + delay;
		Unlock();
	}

	// v0.29.18: marca o alvo para execucao quando o poise quebra (o Papyrus lanca o feitico poisebreak do Inpa). Nao muda movimento nem animacao.
	void SendMarkEvent(TESObjectREFR * victim)
	{
		if(!victim) return;
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PoiseModEvent evn("NahIDWin_Mark", "", 0.0f, (TESForm *)victim);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// v0.29.16: poise quebrado preso (estilo Inpa): o stagger do escalao repete-se enquanto dura o lock, mesmo sem novos golpes.
	void AddHoldJob(UInt32 id, DWORD now, DWORD delay, int tier, UInt32 atk)
	{
		Lock();
		LockJob j; j.nextAt = now + delay; j.fails = 0; j.tier = tier; j.atk = atk;
		if(g_lockJobs.size() > 64) g_lockJobs.clear();
		g_lockJobs[id] = j;
		Unlock();
	}

	// v0.29.3: o agressor (pelo formID) esta atras da vitima? Sem objetos com destrutor: pode usar __try.
	bool AttackerBehind(TESObjectREFR * victim, UInt32 attackerId)
	{
		__try
		{
			TESForm * af = LookupFormByID(attackerId);
			if(af && af->formType == kFormType_Character && HitFromBehind(victim, (TESObjectREFR *)af)) return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
		return false;
	}

	// v0.29.8: alvos que nao devem cair no chao (cair e levantar aumenta o risco de ficarem presos): gigantes (massa da raca), Draugr, Falmer e espectros de gelo (nome da raca).
	std::map<UInt32, bool>	g_noFallRace;
	bool NoFallReadRace(TESObjectREFR * ref, UInt32 * rid, float * mass, char * name, int nameLen)
	{
		__try
		{
			TESRace * race = ((Actor *)ref)->race;
			if(!race || race->formType != kFormType_Race) return false;
			*rid = race->formID;
			*mass = race->data.mass;
			const char * nm = race->fullName.name.data;
			name[0] = 0;
			if(nm) { strncpy_s(name, nameLen, nm, _TRUNCATE); _strlwr_s(name, nameLen); }
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	bool NoFall(TESObjectREFR * ref)
	{
		if(!ref || ref->formType != kFormType_Character || ref->formID == 0x14 || g_cfg.noFallMax < 1 || g_cfg.noFallMax > 3) return false;
		UInt32 rid = 0; float mass = 0.0f; char low[96]; low[0] = 0;
		if(!NoFallReadRace(ref, &rid, &mass, low, sizeof(low))) return false;
		if(mass >= g_cfg.giantMass) return true;
		bool r = false, known = false;
		Lock();
		{
			std::map<UInt32, bool>::iterator it = g_noFallRace.find(rid);
			if(it != g_noFallRace.end()) { r = it->second; known = true; }
		}
		Unlock();
		if(known) return r;
		r = strstr(low, "draugr") || strstr(low, "falmer") || strstr(low, "wraith");
		Lock();
		if(g_noFallRace.size() > 200) g_noFallRace.clear();
		g_noFallRace[rid] = r;
		Unlock();
		return r;
	}

	// tier: 1 = stagger leve, 2 = medio, 3 = pesado (poise quebrou), 4 = BleedOut (postura quebrou)
	void SendStaggerEvent(TESObjectREFR * victim, UInt32 attackerId, int tier)
	{
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) { _MESSAGE("stagger: the SKSE mod event dispatcher is not available"); return; }

		if(tier == 4) EnsureNotifyHook(victim);
		InterlockedIncrement(&g_sinceAck);
		const LONG seq = InterlockedIncrement(&g_seq) & 0x1FFFFF;
		char arg[24];
		_snprintf_s(arg, sizeof(arg), _TRUNCATE, "%d", (int)attackerId);
		const float packed = (float)(seq * 8 + tier);

		// v0.29.3 modelo Maxsu: nivel 1-4 -> magnitude 0.25*nivel+0.01 (o nivel 4, o maior, e 1.0); o grafo escolhe a animacao pelo nivel e pela direccao
		float mag = -1.0f, dir = 0.0f;
		{
			int lvl = 0;
			if(tier >= 1 && tier <= 3) lvl = g_cfg.animTier[tier];
			else if(tier == 7) lvl = g_cfg.exhaustAnim;
			if(lvl > g_cfg.noFallMax && NoFall(victim)) lvl = g_cfg.noFallMax;	// v0.29.8: nunca cai
			if(lvl >= 1 && lvl <= 4) mag = (lvl >= 4) ? 1.0f : (0.25f * (float)lvl + 0.01f);
			// direccao: 0 = o golpe vem da frente (cai para tras); behindDir (0.3, faixa 0.25-0.5 do Stagger Lock Behaviour) = vem de tras (cai para a frente)
			if(attackerId && mag >= 0.0f && AttackerBehind(victim, attackerId)) dir = g_cfg.behindDir;
		}

		Lock();
		g_sentTick[seq & 63] = GetTickCount();
		g_sentSeq[seq & 63] = seq;
		g_sentMag[seq & 63] = mag;
		g_sentDir[seq & 63] = dir;
		Unlock();

		PoiseModEvent evn("NahIDWin_Stagger", arg, packed, (TESForm *)victim);
		if(SafeSend(d, &evn)) InterlockedIncrement(&g_sent);
		else { InterlockedIncrement(&g_faults); _MESSAGE("stagger: sending the mod event FAILED (caught)"); }
	}

	// Combatentes que ja receberam os feitiços do Inpa (substitui o "cloak" dele e a distribuicao geral por SPID):
	// so quem entra em combate leva os scripts. O script ponte da os feitiços ao receber o evento.

	// Atores em combate que o ciclo vigia (ataque perigoso, estado de ataque).
	std::set<UInt32> g_combatants;

	void NoteCombatant(TESObjectREFR * ref, UInt32 id)
	{
		if(!ref || id == 0 || id == 0x14) return;
		Lock();
		{
			if(g_combatants.size() > 4000) g_combatants.clear();
			g_combatants.insert(id);
		}
		Unlock();
	}

	// Furia de um NPC: avisa a ponte (sender = o NPC, numArg = duracao em segundos) para mostrar o brilho/simbolo.
	void SendLifeEvent(TESObjectREFR * ref, int used)
	{
		if(!ref) return;
		EnsureNotifyHook(ref);
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PoiseModEvent evn("NahIDWin_Life", "", (float)used, (TESForm *)ref);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// Execucao: o Papyrus lanca o feitico de execucao do Inpa (ou mata, em gigantes/dragoes). Nao depende do OnHit do Inpa.
	void SendExecuteEvent(TESObjectREFR * ref, const char * tag, float hp = -1.0f, float hpMax = -1.0f)
	{
		if(!ref) return;
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		g_execTick = GetTickCount();
		_MESSAGE("EXECUTION requested: victim=%08X %s (health %.0f of %.0f, the lethal animation needs %.0f or less)", (UInt32)ref->formID, tag, hp, hpMax, hpMax * 0.30f);
		PoiseModEvent evn("NahIDWin_Execute", tag, 0.0f, (TESForm *)ref);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// Deflect: o Papyrus relanca o feitico no conjurador (sender = conjurador, tag = formID do feitico em decimal).
	void SendReflectEvent(TESObjectREFR * ref, UInt32 spellId)
	{
		if(!ref || !spellId) return;
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		char tag[24];
		_snprintf(tag, sizeof(tag), "%u", (unsigned)spellId);
		tag[23] = 0;
		PoiseModEvent evn("NahIDWin_Reflect", tag, 0.0f, (TESForm *)ref);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// Em cada load/novo jogo o estado antigo (poise, postura, furia...) deixa de valer.
	void ClearStates(const char * why)
	{
		Lock();
		const size_t n = g_states.size();
		g_states.clear();
		g_combatants.clear();
		Unlock();
		InterlockedIncrement(&g_statGen); StatCacheClear();
		g_parryUntil = 0;
		g_parryReadyAt = 0;
		g_parryHitDone = 0;
		g_blockHeld = 0;
		g_regenResend = 1;
		g_peril.clear(); g_hostile.clear(); g_flee.clear(); g_deflectOn = 0; g_parryAtkId = 0; memset(g_magicAtk, 0, sizeof(g_magicAtk)); memset(g_dot, 0, sizeof(g_dot));
		g_powerUntil = 0;
		g_livesUsed = 0; g_invulnUntil = 0;
		g_essSent = -1; g_essLast = 0; g_bossMarked.clear(); g_bossLogged.clear(); g_bossListLoaded = false; memset(g_recentAtk, 0, sizeof(g_recentAtk));
		_MESSAGE("%s: cleared %d tracked actors", why, (int)n);
	}

	// Avisa o script ponte de que um save foi carregado (para registar de novo os eventos de animacao do jogador).
	void SendLoadEvent()
	{
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PoiseModEvent evn("NahIDWin_Load", "", 0.0f, NULL);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// ------------------------------------------------------------------ diagnostico
	void WriteSummary(DWORD now, bool force)
	{
		if(!g_cfg.diag || g_cfg.summarySec <= 0) return;
		if(!force && now - g_lastSummary < (DWORD)g_cfg.summarySec * 1000) return;
		g_lastSummary = now;
		Lock();
		const DWORD latCount = g_latCount, latSum = g_latSum, latMax = g_latMax;
		const size_t tracked = g_states.size();
		DWORD kS[8], kM[8], kN[8];
		for(int k = 0; k < 8; k++) { kS[k] = g_latKSum[k]; kM[k] = g_latKMax[k]; kN[k] = g_latKN[k]; }
		Unlock();
		_MESSAGE("SUMMARY: hits=%d applied=%d poiseBreaks=%d postureBreaks=%d light=%d medium=%d parries=%d | shield blocked=%d | events sent=%d acked=%d pending=%d | script started=%d | latency avg=%d ms max=%d ms (n=%d) | tracked=%d faults=%d | truehud=%s",
			(int)g_hits, (int)g_applied, (int)g_breaks, (int)g_postureBreaks, (int)g_lightSent, (int)g_mediumSent, (int)g_parries, (int)g_shieldBlocked, (int)g_sent, (int)g_acks, (int)(g_sent - g_acks), (int)g_scriptReady,
			latCount ? (int)(latSum / latCount) : 0, (int)latMax, (int)latCount, (int)tracked, (int)g_faults, g_hud ? "on" : "off");
		{
			char lb[256]; lb[0] = 0;
			for(int k = 1; k < 8; k++) if(kN[k]) { char c[48]; _snprintf_s(c, sizeof(c), _TRUNCATE, " t%d=%d/%dms(n=%d)", k, (int)(kS[k] / kN[k]), (int)kM[k], (int)kN[k]); strncat_s(lb, sizeof(lb), c, _TRUNCATE); }
			_MESSAGE("SUMMARY papyrus latency by event type (avg/max):%s", lb[0] ? lb : " none yet");
		}
		_MESSAGE("SUMMARY cache: stats hit=%d miss=%d | weapon table hit=%d, outside table=%d, non-weapon cache hit=%d", (int)g_statHits, (int)g_statMiss, (int)g_wtHits, (int)g_wtMiss, (int)g_srcHits);
		if(g_sent > 0 && g_acks == 0)
			_MESSAGE("WARNING: stagger events were sent but the Papyrus script never answered. The script is not running or the mod event was not registered (is NahIDWin.esp enabled? is the .pex installed?)");
		else if(g_sent - g_acks > 3)
			_MESSAGE("WARNING: %d stagger events were not answered by the script (Papyrus lag or lost events).", (int)(g_sent - g_acks));
	}

	void DumpVtable()
	{
		if(g_vtableDumped || !g_cfg.diag || !g_cfg.dumpVtable) return;
		PlayerCharacter * p = Engine::Player();
		if(!p) return;
		g_vtableDumped = true;
		void * holder = (UInt8 *)p + 0x20;
		_MESSAGE("=== VTABLE DUMP: IAnimationGraphManagerHolder of the player (holder %08X, slots 0..19, first 40 bytes of each function) ===", (unsigned)reinterpret_cast<UInt32>(holder));
		for(int slot = 0; slot < 20; slot++)
		{
			void * fn = ReadVtblSlot(holder, slot);
			unsigned char bytes[40];
			char line[128];
			line[0] = 0;
			if(fn && ReadBytes(fn, bytes, 40))
			{
				for(int i = 0; i < 40; i++)
				{
					char two[4];
					_snprintf_s(two, sizeof(two), _TRUNCATE, "%02X", bytes[i]);
					strcat_s(line, sizeof(line), two);
				}
			}
			_MESSAGE("vtbl[%02d] = %08X : %s", slot, (unsigned)reinterpret_cast<UInt32>(fn), line[0] ? line : "(unreadable)");
		}
		_MESSAGE("=== END VTABLE DUMP ===");
	}

	// ------------------------------------------------------------------ o golpe
	float PoiseDamage(const HitInfo & h)
	{
		float dmg;
		if(h.sourceKind == 1)
		{
			int t = h.weaponType;
			if(t < 0 || t > 9) t = 1;
			dmg = h.weaponBase;		// da tabela: peso x fator + base do tipo
			if(t == 0) dmg += h.attacker.unarmed * g_cfg.unarmedMult;	// punhos
			dmg *= h.weaponSf;		// da tabela: 1 + stagger x fator (1 se a arma nao tem stagger)
		}
		else if(h.sourceKind == 2)
		{
			dmg = g_cfg.magicDamage;
		}
		else
		{
			dmg = g_cfg.creatureBase + h.attacker.unarmed * g_cfg.unarmedMult;	// criaturas e ataques sem arma
		}
		if(h.attackerIsActor && h.sourceKind != 2) dmg += h.attacker.mass * g_cfg.attackerMassMult + (float)h.attacker.level * g_cfg.atkLevelDmg;
		if(h.attackerIsActor && h.attacker.isPlayer && g_playerExhausted && g_cfg.exhAtkPoiseMult > 0.0f) dmg *= g_cfg.exhAtkPoiseMult;
		if(h.attackerIsActor && h.sourceKind != 2 && !h.attacker.isPlayer)
		{
			if(h.attacker.cls >= 0 && h.attacker.cls < 8) dmg *= g_cfg.clsAtk[h.attacker.cls];
			if(h.attacker.mass >= g_cfg.giantMass) dmg *= g_cfg.giantDmgMult;
			else if(h.sourceKind == 0) dmg *= g_cfg.creatureDmgMult;
		}

		if(h.projId && h.sourceKind != 2)			dmg *= g_cfg.rangedMult;
		if(h.flags & TESHitEvent::kFlag_PowerAttack)	dmg *= g_cfg.powerMult;
		if(h.flags & TESHitEvent::kFlag_Bash)			dmg *= g_cfg.bashMult;
		if(h.flags & TESHitEvent::kFlag_SneakAttack)	dmg *= g_cfg.sneakMult;
		dmg *= h.victim.isPlayer ? g_cfg.playerTakenMult : g_cfg.npcTakenMult;
		if(!(dmg >= 0.0f && dmg < 100000.0f)) dmg = 0.0f;
		return dmg;
	}

	// v0.29.19: impeto. Devolve o multiplicador do dano de poise/postura deste golpe e depois sobe o nivel do atacante.
	struct MomState { float lvl; DWORD last; int kind; };
	std::map<UInt32, MomState> g_mom;
	// v0.35.0 (Kocho): o bonus de dano da arma e aplicado NO PROPRIO GOLPE (HitHook, antes de o motor tirar a vida), nao por GMST.
	float MomentumHitBonus(DWORD now)
	{
		if(!g_cfg.momEnabled || g_cfg.momDmgPct <= 0.0f || !ModOn()) return 0.0f;
		float lv = 0.0f;
		Lock();
		{
			std::map<UInt32, MomState>::iterator it = g_mom.find(0x14);
			if(it != g_mom.end())
			{
				const float over = (float)(LONG)(now - it->second.last - (DWORD)g_cfg.momWindowMs) / 1000.0f;
				lv = it->second.lvl - (over > 0.0f ? over * g_cfg.momDecay : 0.0f);
			}
		}
		Unlock();
		if(lv <= 0.0f) return 0.0f;
		if(lv > (float)g_cfg.momLevels) lv = (float)g_cfg.momLevels;
		return g_cfg.momDmgPct * (lv / (float)g_cfg.momLevels);
	}
	void MomentumReset()
	{
		Lock(); g_mom.clear(); Unlock();
	}
	// v0.29.19 / v0.34.0: impeto. Devolve o multiplicador do dano de poise/postura deste golpe e depois sobe o nivel do atacante.
	float MomentumFactor(const HitInfo & h, DWORD now)
	{
		if(!g_cfg.momEnabled || !h.attackerIsActor || h.sourceKind != 1 || h.projId) return 1.0f;
		if(!h.attacker.isPlayer && !g_cfg.momNpc) return 1.0f;
		const int t = h.weaponType;
		const bool smallW = g_cfg.momAll || (t == 0 || t == 2) || (h.attacker.isPlayer && g_leftType >= 1 && g_leftType <= 4 && t >= 1 && t <= 4);
		if(!smallW) return 1.0f;
		const bool blocked = (h.flags & TESHitEvent::kFlag_Blocked) != 0;
		float poiseFrac = 1.0f;
		Lock();
		{
			StateMap::iterator ps = g_states.find(h.attackerId);
			if(ps != g_states.end() && ps->second.max > 0.0f) poiseFrac = ps->second.cur / ps->second.max;
		}
		float lv = 0.0f;
		{
			if(g_mom.size() > 300) g_mom.clear();
			std::map<UInt32, MomState>::iterator fi = g_mom.find(h.attackerId);
			if(fi == g_mom.end()) { MomState z; z.lvl = 0.0f; z.last = now; z.kind = -1; fi = g_mom.insert(std::make_pair(h.attackerId, z)).first; }
			MomState & m = fi->second;
			const float over = (float)(LONG)(now - m.last - (DWORD)g_cfg.momWindowMs) / 1000.0f;
			if(over > 0.0f) { m.lvl -= over * g_cfg.momDecay; if(m.lvl < 0.0f) m.lvl = 0.0f; }	// passou a janela: desce aos poucos
			if(poiseFrac * 100.0f < g_cfg.momPoiseLoss) m.lvl = 0.0f;	// levou stagger (poise baixo): perde tudo
			lv = m.lvl;
			if(!blocked)
			{
				int kind = 0; float inc = 1.0f;
				if(h.flags & TESHitEvent::kFlag_PowerAttack) { inc = g_cfg.momPowerInc; kind = 1; }
				else if(h.flags & TESHitEvent::kFlag_Bash) { inc = g_cfg.momBashInc; kind = 2; }
				if(m.kind >= 0 && kind != m.kind) inc *= g_cfg.momVariety;	// variedade de golpes
				m.kind = kind;
				m.lvl += inc;
				if(m.lvl > (float)g_cfg.momLevels) m.lvl = (float)g_cfg.momLevels;
				m.last = now;
			}
		}
		Unlock();
		const float cap = h.attacker.isPlayer ? g_cfg.momCapPlayer : g_cfg.momCapNpc;
		if(cap <= 1.0f) return 1.0f;
		const float f = 1.0f + (cap - 1.0f) * (lv / (float)g_cfg.momLevels);
		static volatile LONG ml = 0;
		if(g_cfg.diag && f > 1.0f && ml < 12) { InterlockedIncrement(&ml); _MESSAGE("momentum: attacker %08X level %.1f -> poise/posture x%.2f", h.attackerId, lv, f); }
		return f;
	}

	// Classe de ataque 1-4: arma (tipo/peso), criatura (massa) ou magia; golpe forte sobe uma classe; gigante = 4.
	int AttackClass(const HitInfo & h)
	{
		int c = 1;
		if(h.sourceKind == 1)
		{
			c = h.weaponCls0;		// da tabela (tipo/peso da arma)
		}
		else if(h.sourceKind == 2) c = g_cfg.magicClass;
		else
		{
			if(h.attacker.mass >= g_cfg.creatureHeavyMass) c = 3;
			else if(h.attacker.mass >= g_cfg.creatureMidMass) c = 2;
		}
		if(h.flags & (TESHitEvent::kFlag_PowerAttack | TESHitEvent::kFlag_Bash)) c++;
		if(h.attackerIsActor && h.attacker.mass >= g_cfg.giantMass) c = (h.flags & (TESHitEvent::kFlag_PowerAttack | TESHitEvent::kFlag_Bash)) ? g_cfg.bigAtkPower : g_cfg.bigAtkNormal;	// v0.29.0: por dificuldade (antes: sempre 4)
		if(c < 1) c = 1;
		if(c > 4) c = 4;
		return c;
	}
	// Defesa: bloqueio ativo ou gigante = classe 4; senao pela armadura.
	int DefenseClass(const ActorStats & s, bool blocking)
	{
		if(blocking && s.isPlayer) return 4;
		if(!s.isPlayer && s.mass >= g_cfg.giantMass) return 4;
		return ArmorClass(s.armor, s.isPlayer);
	}

	// Parry: o atacante (NPC) ganha postura e, se nao estiver imune, leva stagger (ou BleedOut se a postura quebrar).
	// Devolve o tipo de evento a enviar ao atacante (0 = nenhum).
	void NoteMagicAttacker(UInt32 id, DWORD now)
	{
		int slot = 0;
		for(int i = 0; i < 4; i++)
		{
			if(g_magicAtk[i].id == id) { slot = i; break; }
			if(g_magicAtk[i].tick < g_magicAtk[slot].tick) slot = i;
		}
		g_magicAtk[slot].id = id; g_magicAtk[slot].tick = now;
	}
	// Deflect: depois de um parry numa magia, enquanto o jogador segura o bloqueio e tem estamina.
	bool DeflectActive(DWORD now)
	{
		if(!g_cfg.deflectEnabled) return false;
		if(g_cfg.deflectRequireParry && !g_deflectOn) return false;
		if(g_blockHeld == 0 || (g_cfg.deflectRequireParry && now - g_deflectStart > 20000)) { g_deflectOn = 0; return false; }
		PlayerCharacter * p = Engine::Player();
		float c = 1.0f, m = 1.0f;
		if(!p || Engine::LifeState((Actor *)p) != 0) { g_deflectOn = 0; return false; }
		if(ReadAV((Actor *)p, 25, &c, &m) && c <= 1.0f) return false;	// sem magicka: bloqueio normal
		return true;
	}
	bool DeflectBlocks(UInt32 attackerId, DWORD now)
	{
		if(!DeflectActive(now)) return false;
		for(int i = 0; i < 4; i++) if(g_magicAtk[i].id == attackerId && now - g_magicAtk[i].tick < (DWORD)g_cfg.deflectWindowMs) return true;
		return false;
	}
	void ClearMagicAttacker(UInt32 id)
	{
		for(int i = 0; i < 4; i++) if(g_magicAtk[i].id == id) g_magicAtk[i].tick = 0;
	}
	// Deflect continuo (Sekiro): paga magicka e devolve o dano a quem o causou (vida, poise e postura).
	// Devolve a fracao (0..1) do dano que foi desviada. Sem objetos com destrutor.
	float DeflectApply(Actor * self, Actor * attacker, float dmg, DWORD now)
	{
		float c = 0.0f, m = 0.0f;
		if(!(dmg > 0.0f) || !ReadAV(self, 25, &c, &m) || c <= 1.0f) return 0.0f;
		const bool shield = (g_leftType == 10);
		const float perDmg = shield ? g_cfg.deflectCostShield : g_cfg.deflectCostWeapon;
		float cost = dmg * perDmg;
		float frac = 1.0f;
		if(cost > c) { frac = (cost > 0.0f) ? c / cost : 0.0f; cost = c; }
		if(cost > 0.0f) RestoreAV(self, 25, -cost);
		const float ret = dmg * frac * (shield ? g_cfg.deflectRetShield : g_cfg.deflectRetWeapon);
		if(ret > 0.0f && attacker && attacker->formID != 0x14)
		{
			float hc = 0.0f, hm = 0.0f;
			if(ReadAV(attacker, 24, &hc, &hm) && hc > 1.0f) RestoreAV(attacker, 24, -((ret < hc - 1.0f) ? ret : hc - 1.0f));
			ActorStats as;
			if(ReadActorStats(attacker, &as) && as.alive)
			{
				const float mxA = ComputeMax(as), mpA = ComputeMaxPosture(as);
				int kind = 0;
				Lock();
				{
					PoiseState & st = FindOrCreate(as.id, mxA, mpA, now, !as.isPlayer && as.mass >= g_cfg.giantMass);
					Regen(st, now);
					RegenPosture(st, now);
					const bool bleeding = (now < st.bleedUntil) || (now < st.bleedImmuneUntil);
					const bool bossP1 = (as.boss && st.bossUsed == 0);
					if(!bleeding)
					{
						const bool inLock = (now < st.lockUntil);
						st.lastHit = now; st.pLastHit = now;
						if(!inLock && now >= st.protUntil)
						{
							st.cur -= ret * g_cfg.deflectPoiseFactor;
							if(st.cur <= 0.0f) { st.cur = 0.0f; st.lockUntil = now + (DWORD)(g_cfg.lockSecondsNpc * 1000.0f); kind = 3; }
						}
						if(g_cfg.postureEnabled)
						{
							{ float dp = ret * g_cfg.deflectPostureFactor * (inLock ? g_cfg.lockPostureMult : 1.0f); if(inLock && g_cfg.lockPostureCapPct > 0.0f && dp > st.pMax * g_cfg.lockPostureCapPct / 100.0f) dp = st.pMax * g_cfg.lockPostureCapPct / 100.0f; st.pCur += dp; }
							if(st.pCur >= st.pMax && bossP1) { st.pCur = st.pMax * g_cfg.postureResetFraction; kind = 3; }
							else if(st.pCur >= st.pMax)
							{
								st.pCur = st.pMax * g_cfg.postureResetFraction;
								st.cur = mxA; st.lockUntil = 0;
								st.bleedUntil = now + (DWORD)(g_cfg.bleedSeconds * 1000.0f);
								st.bleedImmuneUntil = st.bleedUntil + (DWORD)(g_cfg.bleedExtraImmune * 1000.0f);
								kind = 4;
								InterlockedIncrement(&g_postureBreaks);
							}
						}
					}
				}
				Unlock();
				if(kind == 3 && g_cfg.legacyStagger) AddLockJob(as.id, now, (DWORD)g_cfg.lockRepeatMs);
				if(kind) { SendStaggerEvent((TESObjectREFR *)attacker, 0x14, kind); if(kind == 4) _MESSAGE("DEFLECT: posture break -> BLEEDOUT on %08X", as.id); else _MESSAGE("DEFLECT: poise/posture break -> heavy stagger on %08X", as.id); }
			}
		}
		static DWORD s_lastDeflectFx = 0;
		if(now - s_lastDeflectFx >= 250)
		{
			s_lastDeflectFx = now;
			if(dmg >= 0.5f) { EmitParryFX(true, false); }
			if(g_cfg.diag) { static volatile LONG dl = 0; if(dl < 200) { InterlockedIncrement(&dl); _MESSAGE("DEFLECT: dmg %.1f, magicka -%.1f (%s), returned %.1f to %08X", dmg, cost, shield ? "shield" : "weapon", ret, attacker ? attacker->formID : 0); } }
		}
		return frac;
	}
	// Limitador do dano continuo (Chamas, raios...): devolve true se este golpe de magia deve ser ignorado; *sustained = fluxo continuo.
	bool MagicThrottle(UInt32 victim, UInt32 attacker, UInt32 source, DWORD now, bool * sustained)
	{
		*sustained = false;
		if(g_cfg.magicDotMs <= 0) return false;
		const UInt32 key = victim * 31u ^ attacker * 17u ^ source * 7u ^ 0x9e3779b9u;
		int slot = 0;
		for(int i = 0; i < 16; i++)
		{
			if(g_dot[i].key == key)
			{
				const DWORD dt = now - g_dot[i].tick;
				if(dt < (DWORD)g_cfg.magicDotMs) return true;
				if(dt < 3000) *sustained = true;
				g_dot[i].tick = now;
				return false;
			}
			if(g_dot[i].tick < g_dot[slot].tick) slot = i;
		}
		g_dot[slot].key = key; g_dot[slot].tick = now;
		return false;
	}

	ParryCore::Config BuildParryConfig()
	{
		ParryCore::Config pc;
		pc.enabled          = g_cfg.parryEnabled;
		pc.npcEnabled       = g_cfg.parryNpcEnabled;
		pc.normalWindowMs   = g_cfg.parryWindowMs;
		pc.perfectWindowMs  = g_cfg.parryPerfectMs;
		pc.cooldownMs       = g_cfg.parryCooldownMs;
		pc.requireHeld      = g_cfg.parryRequireHeld;
		pc.checkUnblockable = g_cfg.parryCheckUnblockable;
		return pc;
	}
	// A janela do parry (agora respeitando RequireHeld e CooldownMs atraves do ParryCore).
	ParryCore::ParryTier ParryTierActive(UInt32 defenderId, DWORD now)
	{
		return ParryCore::Evaluate(defenderId, now, BuildParryConfig());
	}
	bool ParryWindowActive(DWORD now)
	{
		return ParryTierActive(0x14, now) != ParryCore::kNone;
	}

	bool ModOn() { return g_cfg.enabled != 0; }

	// ---- v0.33.0: porta de combate. So ha combate quando o jogador esta em combate ou deu/levou um golpe ha menos de HoldSeconds.
	// Fora dele: sem supressao do stagger vanilla, GMST de regeneracao em combate repostos, estados dos NPCs apagados.
	volatile DWORD g_combatUntil = 0;
	volatile LONG g_combatOpen = 0;
	inline bool CombatOpen() { return !g_cfg.combatGate || g_combatOpen != 0; }
	inline void MarkCombat(DWORD now) { g_combatUntil = now + (DWORD)(g_cfg.combatHold * 1000.0f); InterlockedExchange(&g_combatOpen, 1); }

	// Regista no log quando o estado efetivo do mod muda (ligado/desligado).
	void ModStateTick()
	{
		static bool lastOn = true, firstOn = true;
		const bool on = ModOn();
		if(firstOn || on != lastOn)
		{
			firstOn = false; lastOn = on;
			_MESSAGE("MOD SWITCH: effective state = %s (ini Enabled=%d)", on ? "ON" : "OFF", (int)g_cfg.enabled);
		}
	}

	// O poise/postura deste ator esta em exaustao (leva mais dano)?
	// ---- v0.23: custos de estamina ----
	struct NpcWeapon { float w; int t; };
	std::map<UInt32, NpcWeapon> g_npcWeapon;
	void CacheNpcWeapon(UInt32 id, float w, int t)
	{
		Lock();
		if(g_npcWeapon.size() > 600) g_npcWeapon.clear();
		NpcWeapon & n = g_npcWeapon[id]; n.w = w; n.t = t;
		Unlock();
	}
	float WeightCost(float weight)
	{
		return g_cfg.swingBase + (weight > 0.0f ? weight : 0.0f) * g_cfg.swingPerWeight;
	}
	void NpcExhaustNow(Actor * a, UInt32 id, DWORD now);
	void NpcSwingCharge(Actor * a, UInt32 id, DWORD now, int kind);
	void NoteRegenHold(Actor * a, UInt32 id, DWORD now, float level);
	float ActorRaceMass(Actor * a);
	// Estamina gasta ao bloquear: dano x fator x diferenca de classe contra a ARMADURA (nao contra o bloqueio). Guarda partida se nao chega.
	void BlockStamina(Actor * va, const HitInfo & h, float dmg, int atkCls, bool heavyAtk, DWORD now)
	{
		if(g_cfg.dbgNoBlockStam) return;	// [Debug] DisableBlockStamina
		const int armorCls = ArmorClass(h.victim.armor, h.victim.isPlayer);
		int diff = atkCls - armorCls;
		if(diff > 0 && !heavyAtk) diff--;
		float cost = dmg * g_cfg.blockStamFactor * powf(g_cfg.classDiffBase > 1.0f ? g_cfg.classDiffBase : 1.0f, (float)diff);
		if(h.victim.isPlayer && g_leftType == 10) cost *= g_cfg.blockStamShield;
		float c = 0.0f, m = 0.0f;
		if(!ReadAV(va, 26, &c, &m) || m <= 0.0f) return;
		// NPCs pay a percentage of their own max stamina, so a big stamina pool does not make blocking free
		if(!h.victim.isPlayer && g_cfg.npcBlockPct > 0.0f) cost = m * g_cfg.npcBlockPct / 100.0f * powf(g_cfg.classDiffBase > 1.0f ? g_cfg.classDiffBase : 1.0f, (float)diff);
		if(!(cost > 0.0f)) return;
		const float floorV = (!h.victim.isPlayer && g_cfg.npcStamFloorPct > 0.0f) ? m * g_cfg.npcStamFloorPct / 100.0f : 0.0f;
		float avail = c - floorV;
		if(avail < 0.0f) avail = 0.0f;
		const bool broke = cost >= avail;
		const float take = broke ? avail : cost;
		if(take > 0.0f) RestoreAV(va, 26, -take);
		if(!h.victim.isPlayer && g_cfg.creatureRegenPauseMs > 0 && h.victim.mass >= g_cfg.giantMass) NoteRegenHold(va, h.victim.id, now, c - take);
		static volatile LONG bl = 0;
		if(g_cfg.diag && bl < 120) { InterlockedIncrement(&bl); _MESSAGE("block stamina: %08X lost %.1f (hit %.0f, class %d vs armor %d), stamina %.0f -> %.0f%s", h.victim.id, take, dmg, atkCls, armorCls, c, c - take, broke ? " -> GUARD BREAK" : ""); }
		if(!broke) return;
		bool ok = false;
		DWORD lockEnd = 0;
		const float mxV = ComputeMax(h.victim), mpV = ComputeMaxPosture(h.victim);
		Lock();
		{
			PoiseState & st = FindOrCreate(h.victim.id, mxV, mpV, now, !h.victim.isPlayer && h.victim.mass >= g_cfg.giantMass);
			Regen(st, now);
			if(now >= st.bleedUntil && now >= st.lockUntil)
			{
				st.cur = 0.0f;
				lockEnd = now + (DWORD)((h.victim.isPlayer ? g_cfg.lockSecondsPlayer : g_cfg.lockSecondsNpc) * 1000.0f);
				st.lockUntil = lockEnd;
				st.lockTier = 0;
				st.gbUntil = lockEnd;
				st.lastHit = now; st.pLastHit = now;
				if(g_cfg.postureEnabled)
				{
					st.pCur += st.pMax * g_cfg.guardBreakPosture / 100.0f;
					if(st.pCur > st.pMax * 0.95f) st.pCur = st.pMax * 0.95f;
				}
				if(!h.victim.isPlayer) st.staggerUntil = now + (DWORD)g_cfg.staggerGuardMs;
				ok = true;
			}
		}
		Unlock();
		if(!ok) return;
		_MESSAGE("GUARD BREAK: %08X ran out of stamina while blocking -> poise 0, staggerlock", h.victim.id);
		if(h.victim.isPlayer) {
			g_exhaustBlockUntil = lockEnd;
			if(g_cfg.blockReact) SendPlayerAnimEvent("Maxsu_GuardBreakStart", "guardbreak-stamina");
		}
		const bool okS = NativeStaggerTier((TESObjectREFR *)va, 4, (TESObjectREFR *)h.attackerActor);
		if(!okS || g_cfg.legacyStagger) AddLockJob(h.victim.id, now, (DWORD)(okS ? g_cfg.lockRepeatMs : g_cfg.lockRetryMs));
		HudFlash((TESObjectREFR *)va);
	}
	bool ExhaustedId(UInt32 id, DWORD now)
	{
		bool r = false;
		Lock();
		StateMap::iterator it = g_states.find(id);
		if(it != g_states.end() && it->second.exhaustUntil && (LONG)(it->second.exhaustUntil - now) > 0) r = true;
		Unlock();
		return r;
	}

	// O atacante esta a frente do defensor (dentro de +-parryFrontAngle graus)?
	bool InFront(Actor * self, Actor * attacker)
	{
		__try
		{
			if(!self || !attacker) return false;
			const float dx = attacker->pos.x - self->pos.x;
			const float dy = attacker->pos.y - self->pos.y;
			if(dx * dx + dy * dy < 1.0f) return true;
			const float yaw = self->rot.z;
			float d = atan2f(dx, dy) - yaw;
			const float pi = 3.14159265f;
			while(d > pi) d -= 2.0f * pi;
			while(d < -pi) d += 2.0f * pi;
			if(d < 0.0f) d = -d;
			return d <= (float)g_cfg.parryFrontAngle * pi / 180.0f;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return true;
		}
	}

	bool NpcBlockInvalid(UInt32 id, DWORD now);
	volatile DWORD g_parryCapUntil = 0;
	float g_parryCapVal = 0.0f, g_parryBefore = 0.0f, g_parryCapMax = 0.0f, g_parryCapPeak = 0.0f;
	Actor * ActorFromFormId(UInt32 id);
	// ---- ataque perigoso (bosses e criaturas grandes): aviso, ignora o bloqueio; esquivar ou fazer parry
	bool PerilousActive(UInt32 id, DWORD now)
	{
		if(!g_cfg.perilEnabled) return false;
		bool r = false;
		Lock();
		{
			std::map<UInt32, PerilSlot>::iterator it = g_peril.find(id);
			if(it != g_peril.end() && now < it->second.until) r = true;
		}
		Unlock();
		return r;
	}
	void PerilousClear(UInt32 id)
	{
		Lock();
		{
			std::map<UInt32, PerilSlot>::iterator it = g_peril.find(id);
			if(it != g_peril.end()) it->second.until = 0;
		}
		Unlock();
	}
	// Estado de ataque do NPC (0 nada, 1 preparar, 2 golpe...) se for boss/grande e estiver perto do jogador; -1 caso contrario.
	int ReadPerilousCandidate(UInt32 id)
	{
		__try
		{
			Actor * a = ActorFromFormId(id);
			PlayerCharacter * pc = Engine::Player();
			if(!a || !pc || id == 0x14 || (a->flags1 & Actor::kFlags_IsPlayerTeammate)) return -1;
			if(Engine::LifeState(a) != 0) return -1;
			ActorStats st;
			if(!ReadActorStats(a, &st)) return -1;
			if(!st.boss && !(st.mass >= g_cfg.giantMass)) return -1;
			const float dx = a->pos.x - pc->pos.x, dy = a->pos.y - pc->pos.y;
			if(dx * dx + dy * dy > g_cfg.perilRange * g_cfg.perilRange) return -1;
			return (int)((a->actorState.flags08 >> 28) & 0xF);
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
	}
	void SendPerilousEvent(UInt32 id)
	{
		TESObjectREFR * ref = (TESObjectREFR *)ActorFromFormId(id);
		if(!ref) return;
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PoiseModEvent evn("NahIDWin_Perilous", "", 0.0f, (TESForm *)ref);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}
	void TickPerilous(DWORD now)
	{
		if(!g_cfg.perilEnabled || now - g_perilTick < 60) return;
		g_perilTick = now;
		UInt32 ids[256]; int n = 0;
		Lock();
		for(std::set<UInt32>::iterator it = g_combatants.begin(); it != g_combatants.end() && n < 256; ++it) ids[n++] = *it;
		Unlock();
		for(int i = 0; i < n; i++)
		{
			const int as = ReadPerilousCandidate(ids[i]);
			if(as < 0) continue;
			bool start = false;
			Lock();
			{
				PerilSlot & sl = g_peril[ids[i]];
				const bool attacking = (as == 1 || as == 2);
				if(attacking && sl.prev == 0 && now >= sl.ready && (rand() % 100) < g_cfg.perilChance)
				{
					sl.until = now + (DWORD)g_cfg.perilWindowMs;
					sl.ready = now + (DWORD)(g_cfg.perilCooldown * 1000.0f);
					start = true;
				}
				sl.prev = (as == 0) ? 0 : (attacking ? 1 : sl.prev);
				if(as == 0 || as >= 3) sl.prev = 0;
				if(g_peril.size() > 400) g_peril.clear();
			}
			Unlock();
			if(start)
			{
				_MESSAGE("PERILOUS attack: %08X (warning)", ids[i]);
				SendPerilousEvent(ids[i]);
			}
		}
	}

	int CollectEngineHostiles(UInt32 * ids, int n, int cap);
	// ---- vigia de fugas: regista quando um inimigo hostil deixa de estar em combate com vida (para descobrir porque fogem)
	bool ReadFleeInfo(UInt32 id, int * inCombat, float * hp, float * hpMax, float * st, float * stMax, float * dist, float * ex)
	{
		__try
		{
			Actor * a = ActorFromFormId(id);
			PlayerCharacter * pc = Engine::Player();
			if(!a || !pc || Engine::LifeState(a) != 0) return false;
			*inCombat = a->IsInCombat() ? 1 : 0;
			ReadAV(a, 24, hp, hpMax);
			ReadAV(a, 26, st, stMax);
			float t0 = 0.0f, t1 = 0.0f;
			ex[0] = ex[1] = ex[2] = -1.0f;
			if(ReadAV(a, 0, &t0, &t1)) ex[0] = t0;	// Aggression
			if(ReadAV(a, 1, &t0, &t1)) ex[1] = t0;	// Confidence
			if(ReadAV(a, 30, &t0, &t1)) ex[2] = t0;	// SpeedMult
			const float dx = a->pos.x - pc->pos.x, dy = a->pos.y - pc->pos.y;
			*dist = sqrtf(dx * dx + dy * dy);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	void TickFleeWatch(DWORD now)
	{
		if(!g_cfg.diag || now - g_fleeTick < 250) return;
		g_fleeTick = now;
		UInt32 ids[64]; DWORD hitAt[64]; int n = 0;
		Lock();
		for(std::map<UInt32, DWORD>::iterator it = g_hostile.begin(); it != g_hostile.end() && n < 48; ++it) if(now - it->second < 20000) { ids[n] = it->first; hitAt[n] = it->second; n++; }
		Unlock();
		{
			UInt32 eh[16]; const int m = CollectEngineHostiles(eh, 0, 16);	// hostis do jogo, mesmo sem trocar golpes
			for(int k = 0; k < m && n < 64; k++)
			{
				bool dup = false;
				for(int q = 0; q < n; q++) if(ids[q] == eh[k]) { dup = true; break; }
				if(!dup) { ids[n] = eh[k]; hitAt[n] = 0; n++; }
			}
		}
		for(int i = 0; i < n; i++)
		{
			int c = 0; float hp = 0, hm = 0, st = 0, sm = 0, d = 0, ex[3];
			if(!ReadFleeInfo(ids[i], &c, &hp, &hm, &st, &sm, &d, ex)) continue;
			bool log = false, seenLog = false;
			float poise = -1.0f, posture = -1.0f; int bleed = 0;
			Lock();
			{
				FleeSlot & sl = g_flee[ids[i]];
				if(sl.combat == 1 && c == 0 && now - sl.lastLog > 3000) { log = true; sl.lastLog = now; }
				sl.combat = c;
				if(!sl.seen) { sl.seen = 1; seenLog = true; }
				if(log)
				{
					StateMap::iterator it = g_states.find(ids[i]);
					if(it != g_states.end())
					{
						const PoiseState & ps = it->second;
						poise = ps.max > 0.0f ? ps.cur / ps.max : -1.0f;
						posture = ps.pMax > 0.0f ? ps.pCur / ps.pMax : -1.0f;
						bleed = (now < ps.bleedUntil || now < ps.bleedImmuneUntil) ? 1 : 0;
					}
				}
				if(g_flee.size() > 300) g_flee.clear();
			}
			Unlock();
			if(seenLog) _MESSAGE("HOSTILE-SEEN: %08X combat=%d hp=%.0f/%.0f stamina=%.0f/%.0f aggression=%.0f confidence=%.0f speedMult=%.0f dist=%.0f", ids[i], c, hp, hm, st, sm, ex[0], ex[1], ex[2], d);
			if(log) _MESSAGE("FLEE-WATCH: %08X left combat (alive) hp=%.0f/%.0f stamina=%.0f/%.0f poise=%.2f posture=%.2f bleedout=%d dist=%.0f aggression=%.0f confidence=%.0f speedMult=%.0f msSinceHitWithPlayer=%d", ids[i], hp, hm, st, sm, poise, posture, bleed, d, ex[0], ex[1], ex[2], hitAt[i] ? (int)(now - hitAt[i]) : -1);
		}
	}

	int ParryAttacker(const HitInfo & h, DWORD now)
	{
		if(!h.attackerIsActor || !h.attackerActor || h.attacker.isPlayer || !h.attacker.alive) return 0;
		const float mxA = ComputeMax(h.attacker);
		const float mpA = ComputeMaxPosture(h.attacker);
		int kind = g_cfg.parryAttackerStagger ? 1 : 0;	// stagger leve (recuo)
		Lock();
		{
			PoiseState & st = FindOrCreate(h.attacker.id, mxA, mpA, now, !h.attacker.isPlayer && h.attacker.mass >= g_cfg.giantMass);
			Regen(st, now);
			RegenPosture(st, now);
			const bool frozen = (now < st.bleedUntil) || (now < st.bleedImmuneUntil);
			if(frozen) kind = 0;
			else if(g_cfg.postureEnabled)
			{
				float pm = g_cfg.parryAttackerPosture;
				if(PerilousActive(h.attackerId, now)) pm += g_cfg.perilParryPosture;
				st.pCur += mpA * pm;
				st.pLastHit = now;
				if(st.pCur >= st.pMax)
				{
					st.pCur = st.pMax * g_cfg.postureResetFraction;
					st.cur = mxA; st.lockUntil = 0;
					st.bleedUntil = now + (DWORD)(g_cfg.bleedSeconds * 1000.0f);
					st.bleedImmuneUntil = st.bleedUntil + (DWORD)(g_cfg.bleedExtraImmune * 1000.0f);
					kind = 4;
					InterlockedIncrement(&g_postureBreaks);
				}
			}
		}
		Unlock();
		if(g_cfg.parryAttackerStamina > 0.0f)
		{
			float o = 0.0f, m = 0.0f;
			if(ReadAV(h.attackerActor, 26, &o, &m) && o > 0.0f) RestoreAV(h.attackerActor, 26, -(g_cfg.parryAttackerStamina > o ? o : g_cfg.parryAttackerStamina));
		}
		return kind;
	}

	// v0.29.5: execucoes dependem de a vida restante caber no dano da execucao (30% da vida maxima, o mesmo valor do script do Inpa no pacote privado)
	const float kExecPercent = 30.0f;
	void ExecPlan(const HitInfo & h, bool & lethalOK)
	{
		// v0.29.9: o golpe letal (Vanilla/VioLens) nao tem a regra dos 30%: a execucao e do jogo, com os calculos e animacoes dele.
		// Gigantes, chefes e dragoes so a levam se "Executar gigantes/dragoes" estiver ligado; senao ficam sem execucao letal (so o script, se o modo o tiver).
		const bool big = (h.victim.mass >= g_cfg.giantMass || h.victim.boss);
		lethalOK = h.victim.alive && (!big || g_cfg.execBigKill);
	}
	// o agressor e o jogador ou um seguidor dele (sem objetos com destrutor: pode usar __try)
	bool ExecAttackerOk(const HitInfo & h)
	{
		if(h.attackerId == 0x14) return true;
		if(!h.attackerActor || !h.attackerIsActor) return false;
		bool r = false;
		__try { r = (h.attackerActor->flags1 & Actor::kFlags_IsPlayerTeammate) != 0; }
		__except(EXCEPTION_EXECUTE_HANDLER) { r = false; }
		return r;
	}
	volatile UInt32 g_execAtk = 0x14;	// quem executa (lido pelo Papyrus)
	// v0.29.3: condicoes de alcance/arma/chance da execucao (o Kokusen antecipado usa-as na pancada que quebra a postura)
	bool ExecEligible(const HitInfo & h, const char * & why)
	{
		if(g_cfg.execMeleeOnly && (h.weaponType == 7 || h.weaponType == 9)) { why = "ranged weapon"; return false; }
		if(h.attackerActor && h.victimRef && g_cfg.execRange > 0.0f)
		{
			float d = 99999.0f;
			__try
			{
				const float dx = h.attackerActor->pos.x - h.victimRef->pos.x, dy = h.attackerActor->pos.y - h.victimRef->pos.y, dz = h.attackerActor->pos.z - h.victimRef->pos.z;
				d = sqrtf(dx * dx + dy * dy + dz * dz);
			}
			__except(EXCEPTION_EXECUTE_HANDLER) { d = 99999.0f; }
			if(d > g_cfg.execRange) { why = "too far"; return false; }
		}
		const float ch = ((h.flags & TESHitEvent::kFlag_PowerAttack) != 0) ? g_cfg.execPowerChance : g_cfg.execChance;
		if((float)(rand() % 100) >= ch) { why = "chance"; return false; }
		return true;
	}

	void OnHit(TESHitEvent * evn)
	{
		if(!evn || !ModOn()) return;
		const DWORD now = GetTickCount();
		MaybeReloadConfig(now);
		if(g_cfg.diag) WriteSummary(now, false);

		HitInfo h;
		if(!ReadHit(evn, &h)) return;
		if(h.ownSpell) return;
		if(h.victimRef == evn->caster) return;
		if(h.attackerId != 0 && h.attackerId == h.victim.id)
		{
			// um ataque em area (por exemplo o murro no chao de um troll) nao pode atingir quem o fez
			static volatile LONG selfLogged = 0;
			if(g_cfg.diag && selfLogged < 20) { InterlockedIncrement(&selfLogged); _MESSAGE("ignored: self-inflicted hit on %08X (area attack?)", h.victim.id); }
			return;
		}
		if(!h.victim.alive) return;
		if(h.victim.isPlayer ? !g_cfg.applyPlayer : !g_cfg.applyNPCs) return;
		// Hits ambientais sem ator atacante (por exemplo colisao/interacao com teias)
		// nao devem gerar poise, parry ou stagger como se fossem golpes de combate.
		if(!h.attackerIsActor && h.attackerId == 0) return;
		bool dotSustained = false;
		if(h.sourceKind == 2 && h.attackerIsActor && !h.attacker.isPlayer)
		{
			if(h.victim.isPlayer)
			{
				NoteMagicAttacker(h.attackerId, now);
				if(DeflectActive(now))
				{
					// magia durante o deflect: sem dano nem poise/postura; devolvida a quem a lancou (no maximo 1 vez por segundo por conjurador)
					int slot = 0; bool fire = true;
					for(int i = 0; i < 4; i++)
					{
						if(g_reflectId[i] == h.attackerId) { slot = i; if(now - g_reflectTick[i] < 1000) fire = false; break; }
						if(g_reflectTick[i] < g_reflectTick[slot]) slot = i;
					}
					EmitParryFX(true, false);
					if(fire && g_cfg.deflectRecast)
					{
						g_reflectId[slot] = h.attackerId; g_reflectTick[slot] = now;
						_MESSAGE("DEFLECT: magic %08X from %08X reflected", h.sourceId, h.attackerId);
						SendReflectEvent((TESObjectREFR *)h.attackerActor, h.sourceId);
					}
					return;
				}
			}
			if(MagicThrottle(h.victim.id, h.attackerId, h.sourceId, now, &dotSustained)) return;
		}
		else if(h.victim.isPlayer && h.sourceKind != 2) ClearMagicAttacker(h.attackerId);
		if(h.attackerIsActor && h.attackerId != 0 && h.victim.id != 0)
		{
			// quem trocou golpes com o jogador e hostil a ele (usado para escolher a barra do alvo)
			const UInt32 other = h.victim.isPlayer ? h.attackerId : (h.attackerId == 0x14 ? h.victim.id : 0);
			if(other && other != 0x14)
			{
				Lock();
				if(g_hostile.size() > 300) g_hostile.clear();
				g_hostile[other] = now;
				Unlock();
			}
		}
		InterlockedIncrement(&g_hits);
		if(h.victim.isPlayer || h.attacker.isPlayer) { const bool wasClosed = (g_combatOpen == 0); MarkCombat(now); if(wasClosed && g_cfg.combatGate) { ApplyStaminaGMST(); g_regenResend = 1; } }
		if(g_cfg.suppressVanilla || g_cfg.npcGuardRules) { EnsureNotifyHook(h.victimRef); if(h.attackerActor) EnsureNotifyHook((TESObjectREFR *)h.attackerActor); }
		NoteCombatant(h.victimRef, h.victim.id);
		if(h.attackerIsActor && h.attackerActor) NoteCombatant((TESObjectREFR *)h.attackerActor, h.attacker.id);
		if(h.attackerIsActor && !h.attacker.isPlayer && h.sourceKind == 1)
		{
			CacheNpcWeapon(h.attackerId, h.weaponWeight, h.weaponType);
		}

		const float mx = ComputeMax(h.victim);
		const float mp = ComputeMaxPosture(h.victim);
		float dmg = PoiseDamage(h);	// dano "cheio" (sem bloqueio)
		dmg *= MomentumFactor(h, now);	// v0.29.19
		if(dotSustained) dmg *= g_cfg.magicDotMult;
		if(g_cfg.exhaustDmgMult > 1.0f && ExhaustedId(h.victim.id, now)) dmg *= g_cfg.exhaustDmgMult;
		else if(g_cfg.lowStamPoise > 1.0f && g_cfg.stamEnabled && h.victimRef)
		{
			float sc = 0.0f, sm = 0.0f;
			if(ReadAV((Actor *)h.victimRef, 26, &sc, &sm) && sm > 0.0f && sc / sm < g_cfg.lowStamZone) dmg *= g_cfg.lowStamPoise;	// estamina baixa: poise mais fragil
		}
		const bool perilHit = h.victim.isPlayer && h.attackerIsActor && h.sourceKind != 2 && PerilousActive(h.attackerId, now);
		if(perilHit) dmg *= g_cfg.perilDmgMult;
		bool blocked = !perilHit && (h.flags & TESHitEvent::kFlag_Blocked) != 0;	// o ataque perigoso ignora o bloqueio
		if(blocked && !h.victim.isPlayer && g_cfg.npcGuardRules && NpcBlockInvalid(h.victim.id, now))
		{
			blocked = false;	// guarda ainda nao levantada (ou em stagger): conta como golpe sem bloqueio para poise, postura e stagger
			static volatile LONG ibLogged = 0;
			if(g_cfg.diag && ibLogged < 60) { InterlockedIncrement(&ibLogged); _MESSAGE("NPC block ignored: %08X was staggered or had just raised its guard", h.victim.id); }
		}
		const bool heavyHit = (h.flags & (TESHitEvent::kFlag_PowerAttack | TESHitEvent::kFlag_Bash)) != 0;

		if(h.attackerIsActor && h.attacker.isPlayer && h.sourceKind == 1) g_plWeaponType = h.weaponType;
		bool parry = false, immune = false, parryPerfect = false;
		if(g_cfg.dbgNoParry)
		{
			// [Debug] DisableParryWindow: a DLL nao decide nenhum parry
		}
		else if(h.victim.isPlayer && h.attackerActor && h.attackerIsActor && !h.attacker.isPlayer)
		{
			// Fase 1: usa primeiro o veredicto gravado pelo HitHook (fonte unica de verdade) para evitar dessincronia.
			ParryCore::ParryTier latched = ParryCore::kNone;
			const bool hasLatch = ParryCore::PeekHitLatch(0x14, h.attackerId, now, 250, &latched);
			const ParryCore::ParryTier tier = hasLatch ? latched : ParryTierActive(0x14, now);
			const bool inWin = (tier != ParryCore::kNone);
			if(g_cfg.diag && g_parryLogged < 150 && (blocked || inWin))
			{
				InterlockedIncrement(&g_parryLogged);
				_MESSAGE("parry check (%s): hit %u ms after press (normal %d ms, perfect %d ms, held=%d, game blocked=%d) -> %s", hasLatch ? "latch" : "fallback", (unsigned)(g_blockDownTick ? now - g_blockDownTick : 0), g_cfg.parryWindowMs, g_cfg.parryPerfectMs, (int)g_blockHeld, blocked ? 1 : 0, (inWin && (blocked || InFront((Actor *)h.victimRef, h.attackerActor))) ? ParryCore::TierName(tier) : "normal block");
			}
			if(inWin && (hasLatch || blocked || InFront((Actor *)h.victimRef, h.attackerActor))) { immune = true; parry = true; parryPerfect = (tier == ParryCore::kPerfect); }
		}

		if(parry)
		{
			// um golpe conta um parry so (o mesmo atacante nao repete em 300 ms)
			if(h.attackerId == g_parryAtkId && now - g_parryAtkTick < 300) parry = false;
			else { g_parryAtkId = h.attackerId; g_parryAtkTick = now; }
			if(parry && h.sourceKind == 2 && g_cfg.deflectEnabled)
			{
				g_deflectOn = 1; g_deflectStart = now;
				_MESSAGE("DEFLECT: armed (hold block to keep reflecting magic)");
			}
		}

		if(perilHit)
		{
			if(!parry && !immune) _MESSAGE("PERILOUS attack landed on player (block ignored) by %08X", h.attackerId);
			if(parry) _MESSAGE("PERILOUS attack parried: %08X takes extra posture", h.attackerId);
		}
		const int atkCls = AttackClass(h);
		if(h.victim.isPlayer) RefreshWornFromGame(now);	// v0.28.0: a classe de defesa do jogador nao depende do Papyrus
		const int defCls = DefenseClass(h.victim, blocked);
		// Resistencia: um ataque NORMAL de uma classe acima conta como da mesma classe; ataques pesados (golpe forte, bash, gigantes) nao tem esse desconto.
		const bool heavyAtk = (h.flags & (TESHitEvent::kFlag_PowerAttack | TESHitEvent::kFlag_Bash)) != 0 || atkCls == 4;
		const int diffEff = (atkCls > defCls && !heavyAtk) ? atkCls - defCls - 1 : atkCls - defCls;
		const float cmult = powf(g_cfg.classDiffBase > 1.0f ? g_cfg.classDiffBase : 1.0f, (float)diffEff);
		const float poiseDmg = (parry || immune) ? 0.0f : (blocked ? dmg * cmult * (h.victim.isPlayer ? g_cfg.blockedMult : g_cfg.npcBlockedMult) : dmg * cmult);
		float lowHp = 1.0f;
		if(h.victim.hpMax > 0.0f)
		{
			float frac = h.victim.hp / h.victim.hpMax;
			if(frac < 0.0f) frac = 0.0f;
			if(frac > 1.0f) frac = 1.0f;
			lowHp = 1.0f + g_cfg.postureLowHealthBonus * (1.0f - frac);
		}
		const float pcm = (cmult < g_cfg.classPostureFloor ? g_cfg.classPostureFloor : cmult) * ((atkCls == 4) ? g_cfg.severePostureMult : 1.0f);
		const float postureBase = (parry || immune) ? 0.0f : dmg * pcm * g_cfg.postureDamageMult * lowHp * (blocked ? (h.victim.isPlayer ? g_cfg.postureBlockedMult : g_cfg.npcPostureBlockedMult) : 1.0f);
		float postureDmg = postureBase;

		// exaustao: a vitima ficou sem estamina?
		bool exhaustCandidate = false;
		if(g_cfg.exhaustEnabled && (h.victim.isPlayer || g_cfg.exhaustNpc))
		{
			float sc = 100.0f, sm = 100.0f;
			if(ReadAV((Actor *)h.victimRef, 26, &sc, &sm))
			{
				const float fl = (!h.victim.isPlayer && g_cfg.npcStamFloorPct > 0.0f) ? sm * g_cfg.npcStamFloorPct / 100.0f : 0.0f;
				if(sc <= 1.0f || (fl > 0.0f && sc <= fl + 1.0f)) exhaustCandidate = true;
			}
		}

		bool doExec = false, bossStagger = false, kokusenEarly = false, execLethalOK = false;
		bool applied = false, poiseBroke = false, postureBroke = false, poiseWasImmune = false, bleeding = false;
		float before = 0.0f, after = 0.0f, pBefore = 0.0f, pAfter = 0.0f;
		int kind = 0;
		bool holdBleed = false;
		int pbSize = 0;		// v0.29.18: tamanho da animacao do poise quebrado pelo ataque (2 medio, 3 grande, 4 maximo)
		int holdTierNow = 0;	// v0.29.16: escalao (2 medio, 3 grande) do stagger preso; 0 = nao preso
		const bool holdOn = g_cfg.holdEnabled && g_cfg.behavior && g_cfg.staggerMode == 1 && (!h.victim.isPlayer || g_cfg.holdPlayer);
		Lock();
		{
			PoiseState & st = FindOrCreate(h.victim.id, mx, mp, now, !h.victim.isPlayer && h.victim.mass >= g_cfg.giantMass);
			Regen(st, now);
			RegenPosture(st, now);
			before = st.cur;
			pBefore = st.pCur;
			bleeding = (now < st.bleedUntil) || (now < st.bleedImmuneUntil);
			const bool inLock = (now < st.lockUntil);
			const bool poiseProt = (now < st.protUntil);	// v0.29.1
			poiseWasImmune = false;
			const bool bossP1 = (!h.victim.isPlayer && h.victim.boss && st.bossUsed == 0);
			// execucao: golpe de arma do jogador num alvo com a postura quebrada (o boss so e executavel depois de gastar a 1a vida)
			if(g_cfg.execEnabled && ExecAttackerOk(h) && h.sourceKind == 1 && !h.victim.isPlayer && h.victim.alive && !bossP1 &&
				now < st.bleedUntil && now >= st.invulnUntil && (st.lastExec == 0 || now - st.lastExec > 4000))
			{
				// v0.25.1: execucao so com golpe corpo a corpo, de perto, com chance (golpe de poder: chance propria)
				bool okExec = true;
				const char * why = "";
				if(g_cfg.execMeleeOnly && (h.weaponType == 7 || h.weaponType == 9)) { okExec = false; why = "ranged weapon"; }
				if(okExec && h.attackerActor && h.victimRef && g_cfg.execRange > 0.0f)
				{
					float d = 99999.0f;
					__try
					{
						const float dx = h.attackerActor->pos.x - h.victimRef->pos.x, dy = h.attackerActor->pos.y - h.victimRef->pos.y, dz = h.attackerActor->pos.z - h.victimRef->pos.z;
						d = sqrtf(dx * dx + dy * dy + dz * dz);
					}
					__except(EXCEPTION_EXECUTE_HANDLER) { d = 99999.0f; }
					if(d > g_cfg.execRange) { okExec = false; why = "too far"; }
				}
				if(okExec)
				{
					const float ch = ((h.flags & TESHitEvent::kFlag_PowerAttack) != 0) ? g_cfg.execPowerChance : g_cfg.execChance;
					if((float)(rand() % 100) >= ch) { okExec = false; why = "chance"; }
				}
				if(okExec)
				{
					st.lastExec = now; doExec = true;
					ExecPlan(h, execLethalOK);
					if(g_cfg.execLethal && execLethalOK) ArmLethal(st, now);	// v0.29.10: ver LethalAt
				}
				else { static volatile LONG xl = 0; if(g_cfg.diag && InterlockedIncrement(&xl) <= 40) _MESSAGE("execution not requested on %08X: %s", h.victim.id, why); }
			}

			const bool frozen = bleeding || poiseWasImmune || immune;
			if(parry && !bleeding)
			{
				// parry perfeito: o defensor recupera
				st.pCur -= mp * g_cfg.parryDefPostureRecover;
				if(st.pCur < 0.0f) st.pCur = 0.0f;
				st.cur += mx * g_cfg.parryDefPoiseRecover;
				if(st.cur > mx) st.cur = mx;
			}
			if(!frozen)
			{
				applied = true;
				st.lastHit = now;
				st.pLastHit = now;
				const float fracBefore = (mx > 0.0f && !inLock) ? before / mx : 0.0f;
				if(!inLock && !poiseProt)
				{
					st.cur -= poiseDmg;
					if(st.cur <= 0.0f)
					{
						poiseBroke = true;
						st.cur = 0.0f;
						st.lockUntil = now + (DWORD)((h.victim.isPlayer ? g_cfg.lockSecondsPlayer : g_cfg.lockSecondsNpc) * 1000.0f);
						{
							const int baseSz = g_cfg.animTier[3];
							pbSize = (h.attackerIsActor && h.attacker.mass >= g_cfg.giantMass) ? 4 : (heavyHit ? 3 : 2);
							if(pbSize < baseSz) pbSize = baseSz;
						}
						// v0.29.16 (como o Inpa): o alvo fica preso no stagger durante o lock. Golpe leve = medio, golpe forte/bash/gigante = grande (por mais tempo).
						if(holdOn)
						{
							holdTierNow = pbSize;
							st.lockTier = holdTierNow; st.lockAtk = h.attackerId;
							if(!h.victim.isPlayer) st.lockUntil = now + (DWORD)(g_cfg.holdHeavySeconds * 1000.0f);
							if(g_cfg.holdStyle == 1 && !h.victim.isPlayer && now >= st.bleedUntil)
							{
								// v0.29.17: o poise quebrado ajoelha o alvo (bleedout) em vez do stagger preso
								holdBleed = true;
								st.bleedUntil = now + (DWORD)(g_cfg.bleedSeconds * 1000.0f);
								st.bleedImmuneUntil = st.bleedUntil + (DWORD)(g_cfg.bleedExtraImmune * 1000.0f);
								st.lockUntil = 0; st.lockTier = 0;
							}
						}
						else st.lockTier = 0;
					}
				}
				postureDmg = postureBase * (inLock ? g_cfg.lockPostureMult : (fracBefore > g_cfg.tierMid ? g_cfg.postureTierHigh : (fracBefore > g_cfg.tierLow ? g_cfg.postureTierMid : g_cfg.postureTierLow)));
				if(inLock && g_cfg.lockPostureCapPct > 0.0f && postureDmg > st.pMax * g_cfg.lockPostureCapPct / 100.0f) postureDmg = st.pMax * g_cfg.lockPostureCapPct / 100.0f;
				if(g_cfg.postureEnabled)
				{
					st.pCur += postureDmg;
					if(st.pCur >= st.pMax && bossP1)
					{
						// boss na 1a fase: a postura quebrada so da stagger pesado (nao ha bleedout nem execucao)
						bossStagger = true;
						st.pCur = st.pMax * g_cfg.postureResetFraction;
					}
					else if(st.pCur >= st.pMax)
					{
						postureBroke = true;
						st.pCur = st.pMax * g_cfg.postureResetFraction;
						st.cur = mx;
						st.lockUntil = 0;
						st.lockTier = 0;
						if(!h.victim.isPlayer)
						{
							st.bleedUntil = now + (DWORD)(g_cfg.bleedSeconds * 1000.0f);
							st.bleedImmuneUntil = st.bleedUntil + (DWORD)(g_cfg.bleedExtraImmune * 1000.0f);
						}
					}
				}

				// v0.29.3 Kokusen antecipado: a pancada que enche a postura ja e o Kokusen (se falhar, ainda ha a janela normal)
				if(g_cfg.execEnabled && postureBroke && !doExec && ExecAttackerOk(h) && h.sourceKind == 1 && !h.victim.isPlayer && h.victim.alive &&
					now >= st.invulnUntil && (st.lastExec == 0 || now - st.lastExec > 4000))
				{
					const char * whyK = "";
					if(ExecEligible(h, whyK)) { st.lastExec = now; doExec = true; kokusenEarly = true; ExecPlan(h, execLethalOK); if(g_cfg.execLethal && execLethalOK) ArmLethal(st, now); }
					else { static volatile LONG kl = 0; if(g_cfg.diag && InterlockedIncrement(&kl) <= 40) _MESSAGE("Kokusen (early) not requested on %08X: %s", h.victim.id, whyK); }
				}
				// que stagger? (a postura quebrada vence tudo; depois o poise quebrado; depois leve/medio)
				if(postureBroke) kind = h.victim.isPlayer ? (g_cfg.playerPostureBleed ? 4 : 3) : 4;
				if(kokusenEarly && execLethalOK && g_cfg.execMode == 4 && g_cfg.kokusenAnim) kind = 0;	// o Kokusen toca a sua propria animacao pareada: sem ajoelhar
				if(postureBroke && h.victim.isPlayer && g_cfg.brokenSeconds > 0.0f)
				{
					const DWORD be = now + (DWORD)(g_cfg.brokenSeconds * 1000.0f);
					g_playerBrokenUntil = be;
					g_exhaustBlockUntil = be;	// no stamina regen while broken
					float sc = 0.0f, sm = 0.0f;
					if(h.victimRef && ReadAV((Actor *)h.victimRef, 26, &sc, &sm) && sc > 0.0f) RestoreAV((Actor *)h.victimRef, 26, -sc);
					_MESSAGE("POSTURE BROKEN (player): %.1f s exposed (damage x%.1f, stamina 0, no blocking)", g_cfg.brokenSeconds, g_cfg.brokenDmgMult);
				}
				else if(postureBroke) { }	// v0.29.6: o tipo ja foi escolhido acima (antes o poise quebrado sobrepunha o 4 e o NPC ficava livre durante a animacao de execucao)
				else if(poiseBroke && holdBleed) kind = 4;
				else if(poiseBroke || bossStagger) kind = 3;
				else if(inLock)
				{
					// staggerlock: cada golpe sem bloqueio volta a dar stagger pesado (no maximo de 600 em 600 ms)
					if(holdOn && st.lockTier > 0 && !blocked && !parry && now >= st.lightUntil)
					{
						kind = 3; holdTierNow = st.lockTier; st.lightUntil = now + (DWORD)g_cfg.holdRepeatMs;	// cada golpe normal volta a prender
					}
					else if(g_cfg.legacyStagger && !blocked && now >= st.lightUntil) { kind = 3; st.lightUntil = now + 600; }
				}
				else if(!blocked && g_cfg.lightEnabled && (h.victim.isPlayer ? ((g_cfg.legacyStagger || g_cfg.behavior) && g_cfg.lightPlayer) : g_cfg.lightNpc))
				{
					// escalao do poise (depois do golpe) e diferenca de classe decidem o stagger
					const float f2 = (mx > 0.0f) ? before / mx : 1.0f;	// escalao pelo poise ANTES do golpe
					const int d = diffEff;
					int k = 0;
					if(f2 > g_cfg.tierMid) { if(d >= 2) k = 2; else if(d == 1) k = 1; }
					else if(f2 > g_cfg.tierLow) { if(d >= 1 && g_cfg.mediumOnPower) k = 2; else if(d >= 0) k = 1; }
					else { if(d >= -1) k = 2; else k = 1; }
					if(k && now >= st.lightUntil)
					{
						kind = k;
						st.lightUntil = now + (DWORD)(h.victim.isPlayer ? g_cfg.lightCooldownPlayerMs : g_cfg.lightCooldownMs);
					}
				}
			}
			if(kind >= 1 && kind <= 3 && !h.victim.isPlayer) st.staggerUntil = now + (DWORD)g_cfg.staggerGuardMs;
			// exaustao (estamina a zero): so se nada mais mais forte aconteceu neste golpe
			if(exhaustCandidate && kind == 0 && !bleeding && !immune && now >= st.exhaustReadyAt)
			{
				st.exhaustReadyAt = now + (DWORD)(g_cfg.exhaustCooldown * 1000.0f);
				st.exhaustUntil = now + (DWORD)((h.victim.isPlayer ? g_cfg.exhaustSeconds : g_cfg.npcExhaustSeconds) * 1000.0f);
				kind = 7;
			}
			after = st.cur;
			pAfter = st.pCur;
		}
		Unlock();

		if(h.victim.isPlayer)
		{
			const bool above = (mx > 0.0f) && (before / mx > g_cfg.playerStaggerFloor) && !poiseWasImmune;
			g_playerShieldUntil = above ? now + 900 : 0;
			if(blocked && !parry && !immune) g_lastPlayerBlockedTick = now;
		}

		// NPC exausto: recupera estamina logo (a estamina vazia fazia a IA recuar/fugir do combate)
		if(kind == 7 && !h.victim.isPlayer && g_cfg.npcExhaustRecoverPct > 0.0f)
		{
			float c = 0.0f, m = 0.0f;
			if(ReadAV((Actor *)h.victimRef, 26, &c, &m))
			{
				const float target = m * g_cfg.npcExhaustRecoverPct / 100.0f;
				if(target > c) { RestoreAV((Actor *)h.victimRef, 26, target - c); _MESSAGE("EXHAUSTION (NPC) %08X: stamina %.0f -> %.0f of %.0f", h.victim.id, c, target, m); }
			}
		}

		// v0.23: o bloqueio gasta estamina pelo dano absorvido; sem estamina a guarda parte (poise a 0 + staggerlock)
		if(blocked && !parry && !immune && g_cfg.stamEnabled && h.sourceKind != 2 && h.victimRef && h.victim.alive)
			BlockStamina((Actor *)h.victimRef, h, dmg, atkCls, heavyAtk, now);

		if(doExec)
		{
			// v0.29.9: golpe letal (sem regra dos 30%) pelo caminho do modo; o script (30% de dano) so nos modos 2 e 3
			g_execAtk = h.attackerId;
			if(execLethalOK && g_cfg.execMode == 4 && g_cfg.kokusenAnim) SendExecuteEvent(h.victimRef, "kokusen", h.victim.hp, h.victim.hpMax);
			else if(execLethalOK && (g_cfg.execLethal || g_cfg.inpaVanilla)) g_execTick = GetTickCount();
			else if(g_cfg.execMode == 2 || g_cfg.execMode == 3) SendExecuteEvent(h.victimRef, "script", h.victim.hp, h.victim.hpMax);	// v0.29.9: o script so existe nos modos 2 e 3
		}

		// aviso: o poise desceu abaixo do limite (o jogador sabe que esta perto do stagger pesado)
		if(g_cfg.poiseWarnFraction > 0.0f && applied && !poiseBroke && mx > 0.0f &&
			before / mx >= g_cfg.poiseWarnFraction && after / mx < g_cfg.poiseWarnFraction) HudFlash(h.victimRef);

		// estamina do atacante NPC por golpe (desligado por omissao: deixa-se isso aos mods de estamina)
		if(g_cfg.stamEnabled && g_cfg.hitCostNpc > 0.0f && !g_stamBroken && h.attackerActor && h.attackerIsActor &&
			!h.attacker.isPlayer && h.attacker.alive && h.sourceKind != 2)
		{
			float o = 0.0f, n = 0.0f;
			float cost = g_cfg.hitCostNpc;
			float ac = 0.0f, am = 0.0f;
			if(g_cfg.npcStamFloorPct > 0.0f && ReadAV(h.attackerActor, 26, &ac, &am))
			{
				const float room = ac - am * g_cfg.npcStamFloorPct / 100.0f;	// nao desce abaixo do piso
				cost = (room <= 0.0f) ? 0.0f : (room < cost ? room : cost);
			}
			const bool ok = (cost > 0.0f) ? AddStamina(h.attackerActor, -cost, &o, &n) : true;
			if(cost <= 0.0f) { o = ac; n = ac; }
			InterlockedIncrement(&g_stamHits);
			if(cost > 0.0f && (!ok || (o > cost * 1.5f && n > o - cost * 0.5f)))
			{
				g_stamBroken = true;
				_MESSAGE("WARNING: writing the attacker's stamina does not work on this game (%s: %.1f -> %.1f). NPC stamina cost disabled.", ok ? "no effect" : "crashed (caught)", o, n);
			}
		}

		if(h.victim.isPlayer && poiseBroke && (blocked || g_blockHeld) && !parry && g_cfg.blockReact)
			SendPlayerAnimEvent("Maxsu_GuardBreakStart", "guardbreak-poise");
		if(h.victim.isPlayer && (blocked || parry) && h.attackerActor && h.attackerIsActor && !h.attacker.isPlayer)
			PlayerBlockReact(parry ? "parry" : "block", parryPerfect);

		// bloqueio normal (sem parry): o atacante gasta estamina (e nada mais)
		if(blocked && !parry && !immune && g_cfg.blockDrain && g_cfg.blockDrainBase > 0.0f && h.victim.isPlayer && h.attackerActor && h.attackerIsActor &&
			!h.attacker.isPlayer && h.attacker.alive)
		{
			float cost = g_cfg.blockDrainBase * (heavyHit ? g_cfg.blockDrainPower : 1.0f);
			float o = 0.0f, m = 0.0f;
			if(ReadAV(h.attackerActor, 26, &o, &m) && o > 0.0f)
			{
				if(g_cfg.npcStamFloorPct > 0.0f) { const float room = o - m * g_cfg.npcStamFloorPct / 100.0f; if(cost > room) cost = room; }
				if(cost > 0.0f) RestoreAV(h.attackerActor, 26, -(cost > o ? o : cost));
			}
		}

		if(parry)
		{
			InterlockedIncrement(&g_parries);
			const bool isArrowParry = (h.projId != 0 && h.sourceKind != 2);
			const bool isSpellParry = (h.sourceKind == 2);
			if(isArrowParry) _MESSAGE("PARRY [ARROW]: %08X deflected projectile %08X from %08X", h.victim.id, h.projId, h.attackerId);
			else if(isSpellParry) _MESSAGE("PARRY [SPELL]: %08X deflected spell %08X from %08X", h.victim.id, h.sourceId, h.attackerId);
			else _MESSAGE("PARRY: %08X parried %08X", h.victim.id, h.attackerId);
			if(isSpellParry && g_cfg.deflectRecast) SendReflectEvent((TESObjectREFR *)h.attackerActor, h.sourceId);
			if(g_cfg.parryFx && !isArrowParry) SendStaggerEvent(h.victimRef, h.attackerId, 6);
			{
				float c = 0.0f, m = 0.0f;
				const bool okAV = ReadAV((Actor *)h.victimRef, 26, &c, &m) && m > 0.0f;
				// In Inpa mode the Inpa script does the refund (its global is set from the ini); we only add our own refund otherwise.
				const float refund = g_cfg.parryDefStaminaRecover;
				if(okAV && refund > 0.0f) RestoreAV((Actor *)h.victimRef, 26, m * refund);
				if(okAV && h.victim.id == 0x14 && g_cfg.parryCapMs > 0)
				{
					g_parryCapVal = c + m * g_cfg.parryDefStaminaRecover + m * 0.03f;
					g_parryBefore = c;
					g_parryCapMax = m;
					g_parryCapPeak = c;
					g_parryCapUntil = GetTickCount() + (DWORD)g_cfg.parryCapMs;
				}
			}
			const int ak = ParryAttacker(h, now);
			PerilousClear(h.attackerId);
			if(ak && h.attackerActor)
			{
				if(g_cfg.staggerMode == 1 && ak != 4) NativeStaggerTier((TESObjectREFR *)h.attackerActor, 5, h.victimRef);
				else SendStaggerEvent((TESObjectREFR *)h.attackerActor, h.victim.id, ak);
				if(ak == 4) _MESSAGE("POSTURE BREAK (by parry) -> BLEEDOUT: %08X", h.attacker.id);
			}
		}

		if(applied) InterlockedIncrement(&g_applied);
		if(poiseBroke) InterlockedIncrement(&g_breaks);
		if(postureBroke) InterlockedIncrement(&g_postureBreaks);
		if(kind == 1) InterlockedIncrement(&g_lightSent);
		if(kind == 2) InterlockedIncrement(&g_mediumSent);

		if(g_cfg.diag && g_cfg.logHitsMax > 0 && g_hitLogged < g_cfg.logHitsMax)
		{
			InterlockedIncrement(&g_hitLogged);
			_MESSAGE("hit: victim=%08X%s attacker=%08X src=%08X(kind %d type %d w=%.1f stg=%.2f) flags=%X%s%s | vArmor=%.1f vHpMax=%.0f | class %d>%d x%.2f | dmg=%.1f | poise %.1f -> %.1f/%.1f | posture %.1f -> %.1f/%.1f | %s%s%s%s",
				h.victim.id, h.victim.isPlayer ? "(player)" : "", h.attackerId, h.sourceId, h.sourceKind, h.weaponType, h.weaponWeight, h.weaponStagger,
				h.flags, blocked ? " BLOCKED" : "", parry ? " PARRY" : "", h.victim.armor, h.victim.hpMax, atkCls, defCls, cmult, dmg, before, after, mx, pBefore, pAfter, mp,
				bleeding ? "[bleedout/immune] " : "", poiseBroke ? "POISE-BREAK " : "", postureBroke ? "POSTURE-BREAK" : "");
		}

		if(kind && h.victim.isPlayer && g_cfg.logPlayerEvents && g_cfg.diag)
		{
			float sc = 0.0f, sm = 0.0f;
			ReadAV((Actor *)h.victimRef, 26, &sc, &sm);
			_MESSAGE("PLAYER EVENT: kind=%d (1 light, 2 medium, 3 heavy, 4 bleedout, 7 exhaustion) attacker=%08X flags=%X blocked=%d stamina=%.0f/%.0f poise=%.0f/%.0f posture=%.0f/%.0f weaponDrawn=%d",
				kind, h.attackerId, h.flags, blocked ? 1 : 0, sc, sm, after, mx, pAfter, mp, ((Actor *)h.victimRef)->actorState.IsWeaponDrawn() ? 1 : 0);
		}

		if(kind)
		{
			if(kind == 7) _MESSAGE("EXHAUSTION: victim=%08X%s ran out of stamina", h.victim.id, h.victim.isPlayer ? "(player)" : "");
			if(kind >= 3 && kind <= 4 && (poiseBroke || postureBroke || bossStagger || holdTierNow == 0)) _MESSAGE("%s: victim=%08X attacker=%08X (mode %d)", kind == 4 ? "POSTURE BREAK -> BLEEDOUT" : (holdTierNow ? "POISE BREAK -> held stagger" : "POISE BREAK -> heavy stagger"), h.victim.id, h.attackerId, g_cfg.staggerMode);
			bool handled = false;
			if(g_cfg.behavior && g_cfg.staggerMode == 1 && (kind == 1 || kind == 2 || kind == 3))
			{
				// v0.29.16: eventos poise_* do Nemesis. O jogador usa o poise_small como reacao curta; a postura quebrada usa o maior.
				if(kind == 3)
				{
					if(postureBroke) handled = NativeStaggerTier(h.victimRef, 4, (TESObjectREFR *)h.attackerActor);
					else handled = NativeStaggerSize(h.victimRef, holdTierNow ? holdTierNow : (pbSize ? pbSize : (h.victim.isPlayer ? 2 : 3)), (TESObjectREFR *)h.attackerActor);
				}
				else handled = NativeStaggerTier(h.victimRef, h.victim.isPlayer ? 1 : kind, (TESObjectREFR *)h.attackerActor);
			}
			if(handled) { }
			else if(g_cfg.staggerMode == 1 && g_cfg.model >= 1 && (kind == 1 || kind == 2 || kind == 3) && NoFall(h.victimRef))
			{
				// v0.29.8: gigantes, Draugr, Falmer e espectros de gelo: o stagger vai pelo caminho que limita o nivel (nunca cai)
				SendStaggerEvent(h.victimRef, h.attackerId, kind);
				if(kind == 3 && poiseBroke && g_cfg.legacyStagger) AddLockJob(h.victim.id, now, (DWORD)g_cfg.lockRepeatMs);
			}
			else if(g_cfg.staggerMode == 1 && kind != 4 && kind != 5 && kind != 7)
			{
				const bool okS = NativeStagger(h.victimRef);
				if(kind == 3 && !h.victim.isPlayer && ((poiseBroke && g_cfg.legacyStagger) || !okS)) AddLockJob(h.victim.id, now, (DWORD)(okS ? g_cfg.lockRepeatMs : g_cfg.lockRetryMs));
			}
			else SendStaggerEvent(h.victimRef, h.attackerId, kind);
			if(kind >= 3 && kind <= 4) HudFlash(h.victimRef);
			if(kind == 3 && poiseBroke && !holdBleed && !h.victim.isPlayer && g_cfg.holdMarkExec) SendMarkEvent(h.victimRef);
		}
	}

	class HitSink : public BSTEventSink<TESHitEvent>
	{
	public:
		virtual EventResult ReceiveEvent(TESHitEvent * evn, EventDispatcher<TESHitEvent> * dispatcher)
		{
			__try
			{
				const DWORD t0 = GetTickCount();
				g_lastActTick = t0; g_lastActLabel = "OnHit";
				OnHit(evn);
				const DWORD dt = GetTickCount() - t0;
				static volatile LONG slowLogged = 0;
				if(g_cfg.diag && g_cfg.hitchMs > 0 && dt >= 15 && InterlockedIncrement(&slowLogged) <= 60) _MESSAGE("HITCH: OnHit took %u ms", (unsigned)dt);
			}
			__except(EXCEPTION_EXECUTE_HANDLER)
			{
				InterlockedIncrement(&g_faults);
			}
			return kEvent_Continue;
		}
	};
	HitSink g_hitSink;

	// ------------------------------------------------------------------ dano de vida (ponto unico do motor)
	// Na LE 1.9.32.0 todo o dano de vida passa por Actor::HandleHealthDamage (0x006E4700), chamada pelas tabelas de funcoes
	// de Actor, Character e PlayerCharacter. Assim o parry sem dano, a reducao de dano da furia e o bonus em BleedOut
	// funcionam sem Papyrus e sem perks. Enderecos e assinatura confirmados no TESV.exe 1.9.32.0.8 e no TrueHUD LE.
	typedef void (__thiscall * HealthDamageFn)(Actor *, Actor *, float);
	HealthDamageFn	g_origHD[3] = { NULL, NULL, NULL };
	bool			g_hdInstalled = false;

	// amount < 0 = dano. Devolve o dano ajustado. Sem objetos com destrutor: pode usar __try.
	volatile LONG g_ownRestoreBusy = 0;	// 1 = a vida esta a ser reposta pelo proprio mod (nunca conta como dano)

	// ---- vidas extra: 2a vida no nivel Level2, 3a no nivel Level3; enchem ao dormir (o Papyrus repoe g_livesUsed)
	int LivesUnlocked(Actor * a)
	{
		if(!g_cfg.livesEnabled || !a) return 0;
		const int lvl = (int)CALL_MEMBER_FN(a, GetLevel)();
		int n = 0;
		if(lvl >= g_cfg.livesLevel2) n++;
		if(lvl >= g_cfg.livesLevel3) n++;
		return n;
	}
	int LivesAvailable(Actor * a)
	{
		const int u = LivesUnlocked(a) - (int)g_livesUsed;
		return u > 0 ? u : 0;
	}
	// v0.29.16: a flag essencial escreve-se direto na base do NPC (bit 0x02 de actorData.flags, o mesmo que o SetEssential do Papyrus faz): sem evento, sem Papyrus.
	void SendEssentialEvent(TESObjectREFR * ref, bool on)
	{
		__try
		{
			Actor * a = (Actor *)ref;
			if(!a || !a->baseForm || a->baseForm->formType != kFormType_NPC) return;
			UInt32 & fl = ((TESNPC *)a->baseForm)->actorData.flags;
			if(on) fl |= 0x02; else fl &= ~0x02u;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {}
	}
	// Escreve a flag essencial tambem diretamente (o Papyrus tem latencia; assim a flag esta sempre certa no momento do golpe).
	void SetPlayerEssentialDirect(bool on)
	{
		__try
		{
			Actor * pl = (Actor *)Engine::Player();
			if(!pl || !pl->baseForm || pl->baseForm->formType != kFormType_NPC) return;
			UInt32 & fl = ((TESNPC *)pl->baseForm)->actorData.flags;
			if(on) fl |= 0x02; else fl &= ~0x02u;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {}
	}
	int PlayerEssentialFlag()
	{
		__try
		{
			Actor * pl = (Actor *)Engine::Player();
			if(!pl || !pl->baseForm || pl->baseForm->formType != kFormType_NPC) return -1;
			return (((TESNPC *)pl->baseForm)->actorData.flags & 0x02) ? 1 : 0;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
	}
	// Essencial so enquanto ha vidas (e durante o bleedout da vida gasta). Reenvia de 10 em 10 s (o evento pode perder-se logo apos o load).
	void SyncEssential()
	{
		if(!ModOn() || !g_cfg.livesEnabled || !g_cfg.livesEssential) return;
		Actor * pl = (Actor *)Engine::Player();
		if(!pl) return;
		const DWORD now = GetTickCount();
		const LONG want = (LivesAvailable(pl) > 0 || (LONG)(now - g_invulnUntil) < 0) ? 1 : 0;
		SetPlayerEssentialDirect(want != 0);
		if(want != g_essSent)
		{
			_MESSAGE("essential mark (player): %d", (int)want);
			g_essSent = want; g_essLast = now;
		}
	}
	// Atacantes recentes do jogador: ao reviver, voltam a lutar (o SkyTweak consegue isto com StopCombatAlarm).
	void NoteAttackerOfPlayer(UInt32 id, DWORD now)
	{
		if(id == 0 || id == 0x14) return;
		int slot = -1, oldest = 0;
		for(int i = 0; i < 4; i++)
		{
			if(g_recentAtk[i].id == id) { slot = i; break; }
			if(g_recentAtk[i].tick < g_recentAtk[oldest].tick) oldest = i;
		}
		if(slot < 0) slot = oldest;
		g_recentAtk[slot].id = id; g_recentAtk[slot].tick = now;
	}
	volatile LONG g_bossPending = 0;	// formID do boss cuja vida extra acabou de ser gasta
	float AdjustHealthDamage(Actor * self, Actor * attacker, float amount)
	{
		if(!(amount < 0.0f) || !(amount > -1.0e9f) || !ModOn() || g_ownRestoreBusy) return amount;
		__try
		{
			if(!self || self->formType != kFormType_Character) return amount;
			InterlockedIncrement(&g_hdCalls);
			const UInt32 id = self->formID;
			const DWORD now = GetTickCount();
			const bool isPlayer = (id == 0x14);
			if(isPlayer) SyncEssential();
			float result = amount;
			const char * why = "";

			// Janela do parry: so o tempo decide (e o atacante estar a frente). Fora dela o dano e o bloqueio normal do jogo ficam como estao.
			if(isPlayer && attacker && attacker != self && DeflectBlocks(attacker->formID, now))
			{
				const float fr = DeflectApply(self, attacker, -amount, now);
				result = amount * (1.0f - fr);
				why = "deflect";
				if(fr > 0.0f) InterlockedIncrement(&g_hdParryZero);
			}
			else if(isPlayer && g_cfg.parryNoDamage && attacker && attacker != self && ParryWindowActive(now) && InFront(self, attacker))
			{
				result = 0.0f;
				why = "parry";
				InterlockedIncrement(&g_hdParryZero);
			}
			else
			{
				float mult = 1.0f;
				Lock();
				StateMap::iterator it = g_states.find(id);
				if(it != g_states.end())
				{
					const PoiseState & st = it->second;
					if(now < st.bleedUntil && g_cfg.bleedDamageMult != 1.0f)
					{
						mult *= g_cfg.bleedDamageMult;
						why = "bleedout";
						InterlockedIncrement(&g_hdBleed);
					}
				}
				if(isPlayer && attacker && attacker != self && PerilousActive(attacker->formID, now)) { mult *= g_cfg.perilDmgMult; if(why[0] == 0) why = "perilous"; }
				Unlock();
				if(isPlayer && attacker && attacker != self && g_cfg.diffManagePlayer)
					mult *= (float)g_cfg.diffPlayerPct * 0.01f;
				else if(!isPlayer && attacker && attacker->formID == 0x14 && g_cfg.diffManageNpc)
					mult *= (float)g_cfg.diffNpcPct * 0.01f;
				result = amount * mult;
			}
			if(!isPlayer && result < 0.0f && ModOn())
			{
				bool inv = false, lose = false;
				Lock();
				{
					StateMap::iterator ib = g_states.find(id);
					if(ib != g_states.end())
					{
						if(now < ib->second.invulnUntil) inv = true;
						else if(ib->second.bossUsed == 0) lose = true;
					}
				}
				Unlock();
				if(inv) { result = 0.0f; why = "boss invulnerable"; }
				else if(lose && IsBossActor(self))
				{
					// marca-o como essencial logo no 1o golpe (o jogo faz o bleedout verdadeiro quando a vida acaba)
					bool first = false;
					Lock();
					first = g_bossMarked.insert(id).second;
					Unlock();
					if(first) { SendEssentialEvent((TESObjectREFR *)self, true); _MESSAGE("essential mark (boss %08X): 1", id); }
					float curHp = 0.0f, maxHp = 0.0f;
					if(ReadAV(self, 24, &curHp, &maxHp) && curHp + result <= 0.5f && !first)
					{
						Lock();
						{
							StateMap::iterator ib = g_states.find(id);
							if(ib != g_states.end()) { ib->second.bossUsed = 1; ib->second.invulnUntil = now + (DWORD)((g_cfg.bleedSeconds + 3.0f + g_cfg.bossInvuln) * 1000.0f); }
						}
						Unlock();
						InterlockedExchange(&g_bossPending, (LONG)id);
						why = "boss life (essential bleedout)";
					}
				}
			}
			if(isPlayer && result < 0.0f && g_playerExhausted && g_cfg.exhaustBlockMult > 1.0f && (LONG)(now - g_lastPlayerBlockedTick) < 300 && (LONG)(now - g_lastPlayerBlockedTick) >= -50)
			{
				result *= g_cfg.exhaustBlockMult;	// exhausted: the block absorbs less
				why = "exhausted block";
			}
			if(result < 0.0f && g_cfg.gbDmgMult > 1.0f && !g_cfg.inpaVanilla)
			{
				bool gb = false;
				Lock();
				{
					StateMap::iterator ig = g_states.find(id);
					if(ig != g_states.end() && ig->second.gbUntil && (LONG)(now - ig->second.gbUntil) < 0) gb = true;
				}
				Unlock();
				if(gb) { result *= g_cfg.gbDmgMult; why = "guard break"; }
			}
			if(result < 0.0f && g_cfg.redEnabled && self)
			{
				// v0.29.16: o poise que ainda resta reduz o dano de vida (mais forte com armadura melhor). Poise quebrado, postura quebrada ou bleedout = sem reducao.
				ActorStats rs;
				float red = 0.0f;
				if(ReadActorStats(self, &rs))
				{
					int cl = isPlayer ? ArmorClass(rs.armor, true) : ArmorClass(rs.armor, false);
					if(!isPlayer && rs.mass >= g_cfg.giantMass) cl = 3;
					if(cl >= 1 && cl <= 3)
					{
						Lock();
						{
							StateMap::iterator ir = g_states.find(id);
							if(ir != g_states.end() && ir->second.max > 0.0f)
							{
								PoiseState & ps = ir->second;
								Regen(ps, now);
								const bool brk = (now < ps.lockUntil) || (now < ps.bleedUntil) || (now < ps.gbUntil) || (isPlayer && g_playerBrokenUntil && (LONG)(now - g_playerBrokenUntil) < 0);
								if(!brk)
								{
									float fr = ps.cur / ps.max;
									if(fr < 0.0f) fr = 0.0f;
									if(fr > 1.0f) fr = 1.0f;
									red = g_cfg.redClass[cl] * fr * (isPlayer ? g_cfg.redPlayer : g_cfg.redNpc);
								}
							}
						}
						Unlock();
					}
				}
				if(red > 0.0f)
				{
					if(red > 0.85f) red = 0.85f;
					result *= (1.0f - red);
					if(why[0] == 0) why = "poise reduction";
				}
			}
			if(isPlayer && result < 0.0f && g_playerBrokenUntil && (LONG)(now - g_playerBrokenUntil) < 0 && g_cfg.brokenDmgMult > 1.0f)
			{
				result *= g_cfg.brokenDmgMult;	// broken posture: the player is exposed
				why = "broken posture";
			}
			if(!isPlayer && result < 0.0f && g_playerExhausted && attacker && attacker->formID == 0x14 && g_cfg.exhAtkDmgMult > 0.0f && g_cfg.exhAtkDmgMult < 1.0f)
			{
				result *= g_cfg.exhAtkDmgMult;	// exhausted player deals less damage
				why = "exhausted attack";
			}
			// v0.30.0: execucao vanilla / VioLens (modos 1, 3 e Inpa original): o golpe que leva o NPC para a vida baixa ou o mata chega ao motor INTACTO.
			// So assim o jogo (ou o VioLens) decide a animacao de execucao pela vida do alvo; nenhuma reducao nossa (poise, exaustao...) lhe mexe.
			if(!isPlayer && result > amount && amount < 0.0f && attacker && attacker->formID == 0x14 && (g_cfg.execMode == 1 || g_cfg.execMode == 3 || g_cfg.execMode == 5))
			{
				float ec = 0.0f, em = 0.0f;
				if(ReadAV(self, 24, &ec, &em) && em > 0.0f && ec + amount <= 0.35f * em) { result = amount; why = "vanilla execution (left untouched)"; }
			}
			// v0.32.1: o golpe letal (alvo ligado pela postura quebrada) e convertido DEPOIS de todas as nossas reducoes
			if(!isPlayer && result < 0.0f && attacker && attacker->formID == 0x14 && g_cfg.execLethal)
			{
				// v0.29.2: golpe do jogador num alvo em postura quebrada, modo vanilla/VioLens: o golpe e letal; o jogo escolhe a animacao de execucao (VioLens ou vanilla)
				bool lethal = false;
				Lock();
				{
					StateMap::iterator il = g_states.find(id);
					if(il != g_states.end() && LethalReady(il->second, now)) { lethal = true; il->second.lethalUntil = 0; il->second.lethalFrom = 0; }
				}
				Unlock();
				float lc = 0.0f, lm = 0.0f;
				if(lethal && ReadAV(self, 24, &lc, &lm) && lc > 0.0f && -result < lc + 1000.0f)
				{
					result = -(lc + 1000.0f);	// v0.32.1: 1000 de dano, aplicado POR ULTIMO e so ao alvo ligado (postura quebrada). Nenhuma reducao posterior lhe mexe.
					why = "execution (lethal blow)";
					// LethalAt=1 (o golpe que quebra): o motor ja passou da decisao; marca-se tambem aqui na mesma chamada, se o golpe ainda for este
					if(g_cfg.fatalFlag && g_cfg.execLethalAt == 1 && g_curHit && g_curHitTid == GetCurrentThreadId()) LogFatal("late", id, (void *)g_curHit);
				}
			}
			if(!isPlayer && amount < 0.0f && attacker && attacker->formID == 0x14 && g_cfg.diag && g_kochoVictim == id && (LONG)(now - g_kochoAt) < 400)
			{
				static volatile LONG kcLogged = 0;	// no maximo 12 linhas: prova se o dano do golpe (+3C) e o que o motor aplica
				if(InterlockedIncrement(&kcLogged) <= 12)
					_MESSAGE("KOCHO-CHECK: victim=%08X hit total=%.1f (scale x%.2f) engine health damage=%.1f ratio %.2f", id, g_kochoTotal, g_kochoScale, -amount, g_kochoTotal > 0.01f ? -amount / g_kochoTotal : 0.0f);
				g_kochoVictim = 0;
			}
			if(!isPlayer && result < 0.0f && attacker && attacker->formID == 0x14 && g_cfg.diag)
			{
				static volatile LONG lsLogged = 0;	// no maximo 15 linhas: golpes letais do jogador e o que o mod fez ao dano
				float lc2 = 0.0f, lm2 = 0.0f;
				if(lsLogged < 15 && ReadAV(self, 24, &lc2, &lm2) && lc2 + result <= 0.0f)
				{
					InterlockedIncrement(&lsLogged);
					_MESSAGE("LETHAL-SEEN: victim=%08X hp=%.1f/%.1f damage engine=%.1f final=%.1f (%s) execMode=%d", id, lc2, lm2, -amount, -result, why, (int)g_cfg.execMode);
				}
			}
			if(isPlayer && attacker && attacker != self) NoteAttackerOfPlayer(attacker->formID, now);
			if(isPlayer && g_cfg.livesEnabled)
			{
				if(result < 0.0f && now < g_invulnUntil)
				{
					result = 0.0f;
					why = "life invulnerability";
				}
				else if(result < 0.0f)
				{
					float curHp = 0.0f, maxHp = 0.0f;
					if(ReadAV(self, 24, &curHp, &maxHp) && curHp + result <= 0.5f && LivesAvailable(self) > 0)
					{
						InterlockedIncrement(&g_livesUsed);
						if(g_cfg.livesEssential)
						{
							// o dano passa inteiro: o jogo, vendo o jogador essencial (marcado desde o load), faz o bleedout verdadeiro
							SetPlayerEssentialDirect(true);
							const float bs = g_cfg.bleedSeconds < 5.0f ? 5.0f : g_cfg.bleedSeconds;
							g_invulnUntil = now + (DWORD)((bs + 2.0f + g_cfg.livesInvuln) * 1000.0f);
							// o jogador fica "em bleedout" tambem para a nossa logica: sem stagger leve nem golpes a contar (isso cortava o bleedout)
							Lock();
							{
								StateMap::iterator ip = g_states.find(id);
								if(ip != g_states.end())
								{
									ip->second.bleedUntil = now + (DWORD)((bs + 1.0f) * 1000.0f);
									ip->second.bleedImmuneUntil = ip->second.bleedUntil + (DWORD)(g_cfg.bleedExtraImmune * 1000.0f);
									ip->second.pCur = 0.0f; ip->second.cur = ip->second.max;
								}
							}
							Unlock();
							why = "extra life (essential bleedout)";
						}
						else
						{
							result = -(curHp - 1.0f);
							if(result > 0.0f) result = 0.0f;
							g_invulnUntil = now + (DWORD)(g_cfg.livesInvuln * 1000.0f);
							why = "extra life";
						}
						InterlockedExchange(&g_lifePending, 1);
					}
				}
			}
			if(isPlayer)
			{
				static volatile LONG lethalLogged = 0;
				float ch = 0.0f, mh = 0.0f;
				if(lethalLogged < 60 && ReadAV(self, 24, &ch, &mh) && ch + result <= 0.0f)
				{
					InterlockedIncrement(&lethalLogged);
					_MESSAGE("PLAYER LETHAL HIT: hp=%.1f/%.1f damage=%.1f attacker=%08X (%s) essential=%d lives=%d invuln=%d msSinceExecution=%d", ch, mh, -result, attacker ? attacker->formID : 0, why,
						(int)PlayerEssentialFlag(), (int)LivesAvailable(self), (int)((LONG)(now - g_invulnUntil) < 0), g_execTick ? (int)(now - g_execTick) : -1);
				}
			}
			if(isPlayer && g_cfg.diag && g_cfg.logPlayerDamage && g_hdPlayerLogged < 150)
			{
				InterlockedIncrement(&g_hdPlayerLogged);
				_MESSAGE("player health damage: %.1f (after our multipliers %.1f) attacker=%08X", -amount, -result, attacker ? attacker->formID : 0);
			}
			if(g_cfg.diag && result != amount && g_hdLogged < 80)
			{
				InterlockedIncrement(&g_hdLogged);
				_MESSAGE("health hook: victim=%08X attacker=%08X damage %.1f -> %.1f (%s)", id, attacker ? attacker->formID : 0, -amount, -result, why);
			}
			return result;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			InterlockedIncrement(&g_faults);
			return amount;
		}
	}

	void ReviveBoss(Actor * self, UInt32 id);
	void __fastcall HookHD_Actor(Actor * self, void *, Actor * attacker, float amount)
	{
		amount = AdjustHealthDamage(self, attacker, amount);
		g_origHD[0](self, attacker, amount);
		if(g_bossPending && self && (UInt32)g_bossPending == self->formID) ReviveBoss(self, self->formID);
	}
	void __fastcall HookHD_Character(Actor * self, void *, Actor * attacker, float amount)
	{
		amount = AdjustHealthDamage(self, attacker, amount);
		g_origHD[1](self, attacker, amount);
		if(g_bossPending && self && (UInt32)g_bossPending == self->formID) ReviveBoss(self, self->formID);
	}
	// Poe o ator em BleedOut (estado + evento para o Papyrus): usado ao gastar uma vida extra.
	void StartForcedBleed(Actor * self)
	{
		const DWORD now = GetTickCount();
		Lock();
		{
			StateMap::iterator ib = g_states.find(self->formID);
			if(ib != g_states.end())
			{
				ib->second.bleedUntil = now + (DWORD)(g_cfg.bleedSeconds * 1000.0f);
				ib->second.bleedImmuneUntil = ib->second.bleedUntil + (DWORD)(g_cfg.bleedExtraImmune * 1000.0f);
				ib->second.pCur = 0.0f;
				ib->second.cur = ib->second.max;
			}
		}
		Unlock();
		SendStaggerEvent((TESObjectREFR *)self, 0, 4);
	}
	// Depois de o dano que mataria o jogador ter sido limitado a deixar 1 de vida: devolve a vida e avisa o Papyrus (ouro, aviso).
	void ReviveExtraLife(Actor * self)
	{
		InterlockedExchange(&g_lifePending, 0);
		if(g_cfg.livesEssential)
		{
			_MESSAGE("EXTRA LIFE used (#%d): the game does the real bleedout (essential flag=%d), the script restores the health afterwards", (int)g_livesUsed, PlayerEssentialFlag());
			SendLifeEvent((TESObjectREFR *)self, (int)g_livesUsed);
			return;
		}
		float cur = 0.0f, mx = 0.0f;
		if(ReadAV(self, 24, &cur, &mx))
		{
			float target = mx * g_cfg.livesHealthPct / 100.0f;
			if(target < 1.0f) target = 1.0f;
			if(target > cur) RestoreAV(self, 24, target - cur);
		}
		_MESSAGE("EXTRA LIFE used (#%d): health back to %.0f%%, invulnerable %.1f s", (int)g_livesUsed, g_cfg.livesHealthPct, g_cfg.livesInvuln);
		StartForcedBleed(self);
		const DWORD now = GetTickCount();
		g_invulnUntil = now + (DWORD)((g_cfg.bleedSeconds + g_cfg.livesInvuln) * 1000.0f);
		SendLifeEvent((TESObjectREFR *)self, (int)g_livesUsed);
	}
	// Vida do boss gasta: o jogo fez o bleedout (boss essencial); o script espera, repoe a vida e volta ao combate.
	void ReviveBoss(Actor * self, UInt32 id)
	{
		InterlockedExchange(&g_bossPending, 0);
		_MESSAGE("BOSS LIFE used: %08X (essential bleedout; the script restores the health afterwards)", id);
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PoiseModEvent evn("NahIDWin_BossLife", "", g_cfg.bleedSeconds, (TESForm *)self);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	void __fastcall HookHD_Player(Actor * self, void *, Actor * attacker, float amount)
	{
		amount = AdjustHealthDamage(self, attacker, amount);
		g_origHD[2](self, attacker, amount);
		if(g_lifePending) ReviveExtraLife(self);
	}

	bool IsExecutableAddr(const void * p)
	{
		MEMORY_BASIC_INFORMATION mbi;
		if(!p || !VirtualQuery(p, &mbi, sizeof(mbi))) return false;
		const DWORD x = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
		return mbi.State == MEM_COMMIT && (mbi.Protect & x) && !(mbi.Protect & PAGE_GUARD);
	}

	// Troca uma posicao da tabela de funcoes, encadeando com o que la estiver (outro mod pode ja ter trocado).
	bool InstallSlot(UInt32 addr, int idx, void * replacement)
	{
		void ** slot = (void **)addr;
		DWORD protection = 0, ignored = 0;
		if(!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &protection)) return false;
		void * previous = NULL;
		bool ok = false;
		for(int tries = 0; tries < 8; tries++)
		{
			previous = *slot;
			if(!IsExecutableAddr(previous)) break;
			g_origHD[idx] = (HealthDamageFn)previous;
			if(InterlockedCompareExchangePointer(slot, replacement, previous) == previous) { ok = true; break; }
		}
		VirtualProtect(slot, sizeof(void *), protection, &ignored);
		if(ok) _MESSAGE("health hook: slot %08X chained to %p", (unsigned)addr, previous);
		else { g_origHD[idx] = NULL; _MESSAGE("health hook: could not install on slot %08X", (unsigned)addr); }
		return ok;
	}

	void InstallHealthHook()
	{
		if(g_hdInstalled) return;
		if(g_cfg.dbgNoHealth) { _MESSAGE("health hook: NOT installed ([Debug] DisableHealthHook=1)"); return; }
		// a funcao tem de ser mesmo a que esperamos (assinatura do TESV.exe 1.9.32.0.8)
		static const unsigned char expect[16] = { 0x51,0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0x64,0x02,0x00,0x00,0x6A,0x00,0xFF,0xD2 };
		unsigned char have[16];
		if(!ReadBytes((void *)0x006E4700, have, 16) || memcmp(have, expect, 16) != 0)
		{
			_MESSAGE("health hook: the game function at 006E4700 does not match - NOT installed (parry, bleedout bonus and lives disabled)");
			return;
		}
		const bool a = InstallSlot(0x010D00C8, 0, (void *)&HookHD_Actor);
		const bool c = InstallSlot(0x010D1AE0, 1, (void *)&HookHD_Character);
		const bool p = InstallSlot(0x010D2428, 2, (void *)&HookHD_Player);
		// so e seguro se as tres tabelas ficaram trocadas (uma so trocada deixaria o jogador sem protecao)
		g_hdInstalled = a && c && p;
		_MESSAGE("health hook: %s", g_hdInstalled ? "installed (parry, bleedout bonus, lives)" : "PARTIAL - the hooks that did install stay active but some actors are not covered");
		if(!g_hdInstalled) g_hdInstalled = (a || c || p);
	}


	// ------------------------------------------------------------------ escudo de stagger
	// O jogo pede a reacao a um golpe ao grafo de animacao (staggerStart, recoilStart...). Durante a furia (jogador e NPCs)
	// esses pedidos sao ignorados. Os nossos proprios pedidos (g_ownNotify) passam sempre. A funcao original fica encadeada.
	struct NotifyHookEntry { void ** vtbl; void * orig; };
	NotifyHookEntry g_nh[8];
	int				g_nhCount = 0;
	typedef bool (__thiscall * NotifyFnT)(void *, const BSFixedString *);

	void * FindNotifyOrig(void ** vtbl)
	{
		for(int i = 0; i < g_nhCount; i++) if(g_nh[i].vtbl == vtbl) return g_nh[i].orig;
		return NULL;
	}

	volatile DWORD g_exhaustBlockUntil = 0;	// exaustao do jogador: ataque, ataque forte, bloqueio, salto e bash ficam bloqueados no grafo de animacao
	struct BleedAcc { UInt32 id; DWORD tick; int ok; };
	BleedAcc g_bleedAcc[8];
	int g_bleedAccN = 0;
	// NPC: ultimos blockStart vistos (para a carencia da guarda) e estado de stagger.
	struct BlockSeen { UInt32 id; DWORD tick; };
	BlockSeen g_npcBlock[16];
	volatile LONG g_vanillaBlocked = 0, g_guardBlocked = 0;
	bool NpcAttackBusy(UInt32 id, DWORD now);
	bool NpcNoGuard(UInt32 id, DWORD now)
	{
		bool r = NpcAttackBusy(id, now);
		Lock();
		StateMap::iterator it = g_states.find(id);
		if(it != g_states.end() && (now < it->second.lockUntil || now < it->second.bleedUntil || now < it->second.staggerUntil)) r = true;
		Unlock();
		return r;
	}
	void NoteNpcBlockStart(UInt32 id, DWORD now)
	{
		Lock();
		int slot = 0;
		for(int i = 0; i < 16; i++)
		{
			if(g_npcBlock[i].id == id) { slot = i; break; }
			if(g_npcBlock[i].tick < g_npcBlock[slot].tick) slot = i;
		}
		g_npcBlock[slot].id = id; g_npcBlock[slot].tick = now;
		Unlock();
	}
	bool NpcBlockInvalid(UInt32 id, DWORD now)
	{
		if(NpcNoGuard(id, now)) return true;
		bool r = false;
		Lock();
		for(int i = 0; i < 16; i++) if(g_npcBlock[i].id == id && g_npcBlock[i].tick && now - g_npcBlock[i].tick < (DWORD)g_cfg.npcBlockDelayMs) r = true;
		Unlock();
		return r;
	}
	bool IsRagingId(UInt32 id)
	{
		const DWORD now = GetTickCount();
		bool r = false;
		Lock();
		StateMap::iterator it = g_states.find(id);
		if(it != g_states.end() && (now < it->second.bleedUntil)) r = true;
		Unlock();
		return r;
	}

	// Pedido de reacao a golpe? (comeca por stagger/recoil e nao e de paragem)
	bool IsHitReactionName(const char * n)
	{
		if(!n) return false;
		if(_strnicmp(n, "stagger", 7) != 0 && _strnicmp(n, "recoil", 6) != 0) return false;
		if(strstr(n, "Stop") || strstr(n, "stop") || strstr(n, "End") || strstr(n, "Exit")) return false;
		return true;
	}

	// Pedidos de acao do jogador que a exaustao impede (as paragens passam sempre).
	bool IsExhaustBlockedName(const char * n, bool broken)
	{
		if(!n) return false;
		if(broken && _strnicmp(n, "blockStart", 10) == 0) return true;	// broken posture: no blocking
		if(!g_cfg.exhaustBlockActions) return false;
		if(strstr(n, "Stop") || strstr(n, "stop") || strstr(n, "End") || strstr(n, "Exit") || strstr(n, "Release") || strstr(n, "release")) return false;
		if(_strnicmp(n, "attack", 6) == 0 || _strnicmp(n, "bash", 4) == 0 || _strnicmp(n, "blockStart", 10) == 0) return true;
		if(_strnicmp(n, "jump", 4) == 0 && (strstr(n, "Start") || strstr(n, "start"))) return true;
		return false;
	}

	bool HasNoCaseK(const char * s, const char * sub)
	{
		const size_t n = strlen(sub);
		for(; *s; s++) if(_strnicmp(s, sub, n) == 0) return true;
		return false;
	}
	volatile DWORD g_lastBlockHitAnim = 0;
	volatile DWORD g_blockUpTick = 0;	// v0.26.1: diagnostic of block lag (button -> animation graph)
	// Sem objetos com destrutor: pode usar __try.
	struct NpcSwingEv { UInt32 id; int kind; };
	std::vector<NpcSwingEv> g_swingEvents;
	std::map<UInt32, DWORD> g_swingEvLast;
	void QueueNpcSwing(UInt32 id, int kind)
	{
		const DWORD now = GetTickCount();
		Lock();
		DWORD & last = g_swingEvLast[id];
		if(now - last >= 350 && g_swingEvents.size() < 48)
		{
			last = now;
			NpcSwingEv e; e.id = id; e.kind = kind;
			g_swingEvents.push_back(e);
		}
		if(g_swingEvLast.size() > 600) g_swingEvLast.clear();
		Unlock();
	}
	bool ShouldBlockNotify(void * holder, const BSFixedString * evn)
	{
		__try
		{
			if(g_cfg.diag && g_cfg.hitchMs > 0 && GetCurrentThreadId() == g_mainTid)
			{
				static volatile DWORD lastNotify = 0;
				static volatile LONG hitchLogged = 0;
				const DWORD tn = GetTickCount();
				const DWORD gap = tn - lastNotify;
				lastNotify = tn;
				if(gap >= (DWORD)g_cfg.hitchMs && gap < 2500 && (DWORD)(tn - g_lastActTick) < 8000 && InterlockedIncrement(&hitchLogged) <= 60)
					_MESSAGE("HITCH: game thread gap %u ms in combat (last NahIDWin action: %s, %u ms ago)", (unsigned)gap, g_lastActLabel, (unsigned)(tn - g_lastActTick));
			}
			if(g_cfg.diag && evn && evn->data && holder && (HasNoCaseK(evn->data, "killmove") || HasNoCaseK(evn->data, "pairedStart")))
			{
				static volatile LONG kmLogged = 0;	// no maximo 15 linhas: o motor tentou uma execucao?
				if(InterlockedIncrement(&kmLogged) <= 15) _MESSAGE("KILLMOVE-EVENT: '%s' on %08X (main=%d)", evn->data, *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C), (GetCurrentThreadId() == g_mainTid) ? 1 : 0);
			}
			if(g_cfg.diag && evn && evn->data && (_strnicmp(evn->data, "block", 5) == 0 || _strnicmp(evn->data, "recoil", 6) == 0 || _strnicmp(evn->data, "parry", 5) == 0 || _strnicmp(evn->data, "bleed", 5) == 0 || _strnicmp(evn->data, "stagger", 7) == 0 || _strnicmp(evn->data, "ragdoll", 7) == 0 || _strnicmp(evn->data, "knock", 5) == 0 || _strnicmp(evn->data, "getup", 5) == 0 || _strnicmp(evn->data, "killmove", 8) == 0 || _strnicmp(evn->data, "pairedStart", 11) == 0))
			{
				static volatile LONG animLogged = 0;
				if(animLogged < 300 && *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C) == 0x14)
				{
					InterlockedIncrement(&animLogged);
					_MESSAGE("PLAYER-ANIM-EVENT: %s (own=%d main=%d tid=%u t=%u exhausted=%d)", evn->data, (int)g_ownNotify, (GetCurrentThreadId() == g_mainTid) ? 1 : 0, (unsigned)GetCurrentThreadId(), (unsigned)GetTickCount(), (int)g_playerExhausted);
				}
				// v0.26.1: how long the block button took to reach the graph (and the release). Values above ~150 ms mean the game thread was late.
				static volatile LONG lagLogged = 0;
				if(*(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C) == 0x14 && !g_ownNotify && _stricmp(evn->data, g_cfg.blockHitEvent) == 0)
					g_lastNativeBlockHitTick = GetTickCount();
				if(lagLogged < 150 && *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C) == 0x14 && !g_ownNotify)
				{
					const DWORD tl = GetTickCount();
					if(_stricmp(evn->data, "blockStart") == 0 && g_blockDownTick && tl - g_blockDownTick < 3000)
					{ InterlockedIncrement(&lagLogged); _MESSAGE("BLOCK-LAG: blockStart reached the graph %u ms after the button press (parry window %d ms)", (unsigned)(tl - g_blockDownTick), (int)g_cfg.parryWindowMs); }
					else if(_stricmp(evn->data, "blockStop") == 0 && g_blockUpTick && tl - g_blockUpTick < 3000)
					{ InterlockedIncrement(&lagLogged); _MESSAGE("BLOCK-LAG: blockStop reached the graph %u ms after the button release", (unsigned)(tl - g_blockUpTick)); g_blockUpTick = 0; }
				}
			}
			// golpe forte: os "attackPowerStart*" sao ENTRADAS do grafo (o Papyrus nao as ve); o gancho ve-as no jogador e nos NPC
			if(evn && evn->data && (_strnicmp(evn->data, "attackPowerStart", 16) == 0 || _strnicmp(evn->data, "bashPowerStart", 14) == 0) && holder)
			{
				const UInt32 pid = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);
				const DWORD pnow = GetTickCount();
				static volatile LONG powLogged = 0;
				if(g_cfg.diag && powLogged < 40) { InterlockedIncrement(&powLogged); _MESSAGE("power attack input: %s on %08X", evn->data, pid); }
				if(pid == 0x14) g_powerIntent = pnow;

			}
			// v0.29.18: um NPC com poise/postura quebrados nao ataca nem levanta a guarda ate o tempo acabar (sem parar o movimento nem Papyrus)
			// v0.37.0: o mesmo vale para o NPC exausto (antes recebia um stagger que o atirava ao chao)
			if(!g_ownNotify && evn && evn->data && holder && (_strnicmp(evn->data, "attackStart", 11) == 0 || _strnicmp(evn->data, "attackPowerStart", 16) == 0 || _strnicmp(evn->data, "bashStart", 9) == 0 || _strnicmp(evn->data, "bashPowerStart", 14) == 0 || _strnicmp(evn->data, "blockStart", 10) == 0))
			{
				const UInt32 hid = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);
				if(hid != 0 && hid != 0x14)
				{
					bool held = false;
					const DWORD hn = GetTickCount();
					Lock();
					{ StateMap::iterator hs = g_states.find(hid); if(hs != g_states.end()) held = (hs->second.lockUntil && (LONG)(hn - hs->second.lockUntil) < 0) || (hs->second.bleedUntil && (LONG)(hn - hs->second.bleedUntil) < 0); }
					Unlock();
					if(held)
					{
						static volatile LONG heldLogged = 0;
						if(g_cfg.diag && InterlockedIncrement(&heldLogged) <= 12) _MESSAGE("NPC held: swallowed '%s' on %08X", evn->data, hid);
						return true;
					}
				}
			}
			// v0.30.0: o custo de estamina do golpe do NPC vem do evento de animacao do proprio ataque (tipo exacto: normal / forte / bash), sem ler estados a cada 60 ms
			if(!g_ownNotify && g_cfg.stamEnabled && g_cfg.npcSwingCharge && evn && evn->data && holder)
			{
				int sk = -1;
				if(_strnicmp(evn->data, "attackPowerStart", 16) == 0) sk = 1;
				else if(_strnicmp(evn->data, "attackStart", 11) == 0) sk = 0;
				else if(_strnicmp(evn->data, "bashPowerStart", 14) == 0 || _strnicmp(evn->data, "bashStart", 9) == 0) sk = 2;
				if(sk >= 0)
				{
					const UInt32 sid = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);
					if(sid != 0 && sid != 0x14 && ModOn()) QueueNpcSwing(sid, sk);
				}
			}
			const bool brokenNow = g_playerBrokenUntil && (LONG)(GetTickCount() - g_playerBrokenUntil) < 0;
			if(!g_ownNotify && ModOn() && (brokenNow || (g_exhaustBlockUntil && (LONG)(GetTickCount() - g_exhaustBlockUntil) < 0)) && evn && IsExhaustBlockedName(evn->data, brokenNow))
			{
				const UInt32 pid = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);
				if(pid == 0x14)
				{
					static volatile LONG swLogged = 0;
					if(g_cfg.diag && InterlockedIncrement(&swLogged) <= 40) _MESSAGE("BLOCK-SWALLOWED: '%s' on the player was blocked by the mod (reason: %s)", evn->data, brokenNow ? "posture broken" : "exhaustion BlockActions");
					InterlockedIncrement(&g_shieldBlocked); return true;
				}
			}
			if(g_ownNotify || !ModOn()) return false;
			if(g_cfg.npcGuardRules && evn && evn->data && _stricmp(evn->data, "blockStart") == 0)
			{
				const UInt32 gid = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);
				if(gid != 0x14 && gid != 0)
				{
					const DWORD gnow = GetTickCount();
					if(NpcNoGuard(gid, gnow))
					{
						if(InterlockedIncrement(&g_guardBlocked) <= 40) _MESSAGE("NPC guard: %08X cannot block while staggered/locked", gid);
						return true;
					}
					NoteNpcBlockStart(gid, gnow);
				}
				return false;
			}
			if((LONG)(GetTickCount() - g_ownAnimUntil) < 0) return false;
			if(!evn || !IsHitReactionName(evn->data)) return false;
			const UInt32 id = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);	// formID do ator (holder = ator + 0x20)
			if(g_cfg.suppressVanilla && id == 0x14)
			{
				if(!g_cfg.behavior && id == 0x14 && (LONG)(GetTickCount() - g_playerShieldUntil) >= 0) return false;	// poise at or below the floor: vanilla stagger (and SBS) take over (v0.29.16: com o Behavior so os nossos eventos reagem)
				if(g_blockHeld) return false;	// v0.29.12: com o bloqueio premido o jogo gere o recuo do bloqueio; engoli-lo prendia o bloqueio
				// so o mod decide o stagger: reacoes de golpe do jogo bloqueadas (o recuo do parry do Inpa passa)
				if(!(id == g_parryAtkId && GetTickCount() - g_parryAtkTick < 1500))
				{
					if(InterlockedIncrement(&g_vanillaBlocked) <= 60) _MESSAGE("vanilla stagger blocked: %s on %08X", evn->data, id);
					return true;
				}
				return false;
			}
			if(id != 0x14 || !IsRagingId(id)) return false;
			InterlockedIncrement(&g_shieldBlocked);
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// Regista se o grafo de animacao aceitou o pedido de BleedoutStart (o Papyrus repete ate aceitar).
	void NoteBleedResult(void * holder, const BSFixedString * evn, bool ok)
	{
		__try
		{
			if(!evn || !evn->data || _stricmp(evn->data, "BleedoutStart") != 0) return;
			const UInt32 id = *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C);
			int k = -1;
			for(int i = 0; i < g_bleedAccN; i++) if(g_bleedAcc[i].id == id) { k = i; break; }
			if(k < 0) { k = (g_bleedAccN < 8) ? g_bleedAccN++ : 0; }
			g_bleedAcc[k].id = id; g_bleedAcc[k].tick = GetTickCount(); g_bleedAcc[k].ok = ok ? 1 : 0;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {}
	}


	// v0.29.16 (M2): se o stagger do jogador acaba com o bloqueio ainda premido e o jogo perdeu o blockStart, a DLL reenvia-o (sem Papyrus).
	volatile DWORD g_blockResendAt = 0;
	void NoteBlockResend(void * holder, const BSFixedString * evn)
	{
		__try
		{
			if(!evn || !evn->data || !holder || *(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C) != 0x14) return;
			const char * n = evn->data;
			if(_stricmp(n, "staggerStart") == 0 || (_strnicmp(n, "poise_", 6) == 0 && strstr(n, "start")) || _strnicmp(n, "recoilLarge", 11) == 0 || _strnicmp(n, "bleedout", 8) == 0) { g_blockResendAt = 0; return; }	// outra reacao a comecar: cancela
			if(g_ownNotify || !g_cfg.blockResend || !g_blockHeld) return;
			if(_stricmp(n, "staggerStop") == 0 || _stricmp(n, "recoilStop") == 0 || _stricmp(n, "poise_stop") == 0) g_blockResendAt = GetTickCount() + 120;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {}
	}

	void NativePlayerSwing(const char * ev);
	bool __fastcall HookNotify(void * holder, void *, const BSFixedString * evn)
	{
		void ** vtbl = NULL;
		__try { vtbl = *(void ***)holder; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
		void * orig = FindNotifyOrig(vtbl);
		if(!orig) return false;
		if(ModOn() && CombatOpen() && ShouldBlockNotify(holder, evn)) return true;	// v0.30.0: desligado = o gancho so repassa
		const bool r = ((NotifyFnT)orig)(holder, evn);
		NoteBleedResult(holder, evn, r);
		NoteBlockResend(holder, evn);
		// v0.28.0 (Etapa C): o golpe do jogador e cobrado aqui, quando o grafo aceita o inicio do ataque (sem Papyrus)
		if(r && g_cfg.nativeSwing == 1 && evn && evn->data && !g_ownNotify)
		{
			__try
			{
				if(*(UInt32 *)((UInt8 *)holder - 0x20 + 0x0C) == 0x14) NativePlayerSwing(evn->data);
			}
			__except(EXCEPTION_EXECUTE_HANDLER) { }
		}
		return r;
	}

	void EnsureNotifyHook(TESObjectREFR * ref)
	{
		if(!ref || g_cfg.dbgNoNotify) return;
		void * holder = (UInt8 *)ref + 0x20;
		void ** vtbl = NULL;
		__try { vtbl = *(void ***)holder; } __except(EXCEPTION_EXECUTE_HANDLER) { return; }
		if(!vtbl || FindNotifyOrig(vtbl) || g_nhCount >= 8) return;
		void ** slot = &vtbl[g_cfg.nativeSlot];
		void * previous = *slot;
		if(!IsExecutableAddr(previous)) { _MESSAGE("stagger shield: slot not executable, NOT installed"); return; }
		DWORD protection = 0, ignored = 0;
		if(!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &protection)) return;
		g_nh[g_nhCount].vtbl = vtbl;
		g_nh[g_nhCount].orig = previous;
		g_nhCount++;
		*slot = (void *)&HookNotify;
		VirtualProtect(slot, sizeof(void *), protection, &ignored);
		_MESSAGE("stagger shield: hook installed on table %p (slot %d chained to %p)", vtbl, g_cfg.nativeSlot, previous);
	}

	// ------------------------------------------------------------------ dificuldade do jogo (vida estilo Sekiro)
	SettingCollectionMap ** g_gmstColl = (SettingCollectionMap **)0x012E7164;

	// v0.30.0: o valor original de cada Game Setting que o mod muda fica guardado na 1a escrita; ao desligar o mod voltam todos de uma vez
	std::map<std::string, float> g_gmstOrig;
	void RememberGmst(const char * name, float v)
	{
		if(g_gmstOrig.find(name) == g_gmstOrig.end()) g_gmstOrig[name] = v;
	}
	bool SetGMSTFloat(const char * name, float value)
	{
		__try
		{
			SettingCollectionMap * c = *g_gmstColl;
			if(!c) return false;
			Setting * st = c->items.Get(name);
			if(!st || !st->name || st->name[0] != 'f') return false;
			RememberGmst(name, st->data.f32);
			st->data.f32 = value;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void ApplyHealthGMST()
	{
		if(!g_cfg.healthEnabled || !g_dataLoaded || !ModOn()) return;
		static const char * toPC[6] = { "fDiffMultHPToPCVE", "fDiffMultHPToPCE", "fDiffMultHPToPCN", "fDiffMultHPToPCH", "fDiffMultHPToPCVH", "fDiffMultHPToPCL" };
		static const char * byPC[6] = { "fDiffMultHPByPCVE", "fDiffMultHPByPCE", "fDiffMultHPByPCN", "fDiffMultHPByPCH", "fDiffMultHPByPCVH", "fDiffMultHPByPCL" };
		int ok = 0;
		for(int i = 0; i < 6; i++)
		{
			if(SetGMSTFloat(toPC[i], g_cfg.healthTaken)) ok++;
			if(SetGMSTFloat(byPC[i], g_cfg.healthDealt)) ok++;
		}
		_MESSAGE("health: set %d/12 difficulty multipliers (damage taken x%.2f, damage dealt x%.2f - the game difficulty no longer changes health damage)", ok, g_cfg.healthTaken, g_cfg.healthDealt);
	}

	// v0.29.9: resistencias e bloqueio (antes so o Papyrus mexia nestes game settings, e so ao mexer no menu). Agora a DLL aplica-os ao carregar o jogo e
	// sempre que o .ini muda; o teto do bloqueio (fBlockMax, 0.8 no jogo) tambem e uma opcao: sem subi-lo, a base do escudo/arma a 1.0 nunca passa de 80%.
	bool WriteGMSTRaw(const char * name, float v)
	{
		__try
		{
			SettingCollectionMap * c = *g_gmstColl;
			if(!c) return false;
			Setting * st = c->items.Get(name);
			if(!st || !st->name || st->name[0] != 'f') return false;
			st->data.f32 = v;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	void RestoreAllGMST()
	{
		int n = 0;
		for(std::map<std::string, float>::iterator it = g_gmstOrig.begin(); it != g_gmstOrig.end(); ++it)
			if(WriteGMSTRaw(it->first.c_str(), it->second)) n++;
		_MESSAGE("mod off: %d game settings restored to the game's own values", n);
	}

	void ApplyResistGMST()
	{
		if(!g_dataLoaded || !ModOn()) return;
		struct Row { const char * name; float v; };
		const Row rows[5] = {
			{ "fPlayerMaxResistance", g_cfg.resMaxRes }, { "fMaxArmorRating", g_cfg.resMaxArmor },
			{ "fShieldBaseFactor", g_cfg.resShield }, { "fBlockWeaponBase", g_cfg.resWeapon }, { "fBlockMax", g_cfg.resBlockMax } };
		static float last[5] = { -2.0f, -2.0f, -2.0f, -2.0f, -2.0f };
		for(int i = 0; i < 5; i++)
		{
			if(rows[i].v < 0.0f) continue;
			const bool ok = SetGMSTFloat(rows[i].name, rows[i].v);
			if(last[i] != rows[i].v) { last[i] = rows[i].v; _MESSAGE("resist: %s = %.3f (%s)", rows[i].name, rows[i].v, ok ? "applied" : "NOT FOUND"); }
		}
	}

	bool GetGMSTFloat(const char * name, float * out)
	{
		__try
		{
			SettingCollectionMap * c = *g_gmstColl;
			if(!c) return false;
			Setting * st = c->items.Get(name);
			if(!st || !st->name || st->name[0] != 'f') return false;
			*out = st->data.f32;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// v0.29.12: custos de estamina do jogo (a DLL cobra os dela) e regeneracao: a DLL aplica e repoe, o Papyrus ja nao mexe nestes Game Settings.
	// Os valores originais ficam guardados na 1a leitura; com o mod desligado (ou a opcao desligada) voltam a eles.
	void ApplyStaminaGMST()
	{
		if(!g_dataLoaded) return;
		static const char * names[10] = {
			"fStaminaAttackWeaponBase", "fStaminaAttackWeaponMult", "fPowerAttackStaminaPenalty", "fStaminaBashBase", "fStaminaPowerBashBase", "fStaminaBlockBase", "fStaminaBlockMult",
			"fCombatStaminaRegenRateMult", "fStaminaRegenDelayMax", "fDamagedStaminaRegenDelay" };
		static float orig[10];
		static bool have[10] = { false, false, false, false, false, false, false, false, false, false };
		const bool on = ModOn() && g_cfg.stamEnabled;
		const float want[10] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, g_cfg.stCombatGmst, g_cfg.stDelayMax, g_cfg.stDamagedDelay };
		for(int i = 0; i < 10; i++)
		{
			float cur = 0.0f;
			if(!GetGMSTFloat(names[i], &cur)) continue;
			if(!have[i]) { orig[i] = cur; have[i] = true; }
			const bool managed = on && (i < 7 ? g_cfg.stZeroCosts != 0 : (g_cfg.stOwnRegen != 0 && CombatOpen()));
			const float target = managed ? want[i] : orig[i];
			if(fabsf(cur - target) > 0.0001f && SetGMSTFloat(names[i], target))
				_MESSAGE("stamina: %s %.3f -> %.3f", names[i], cur, target);
		}
	}

	Actor * ActorFromFormId(UInt32 id);
	// ---- v0.23: o NPC paga estamina por cada balanco de arma (inicio da animacao de ataque) ----
	std::map<UInt32, int> g_npcAtkPrev;
	int ReadAttackState(UInt32 id)
	{
		__try
		{
			Actor * a = ActorFromFormId(id);
			PlayerCharacter * pc = Engine::Player();
			if(!a || !pc || id == 0x14 || (a->flags1 & Actor::kFlags_IsPlayerTeammate)) return -1;
			if(Engine::LifeState(a) != 0) return -1;
			const float dx = a->pos.x - pc->pos.x, dy = a->pos.y - pc->pos.y;
			if(dx * dx + dy * dy > g_cfg.npcSwingRange * g_cfg.npcSwingRange) return -1;
			return (int)((a->actorState.flags08 >> 28) & 0xF);
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
	}
	std::map<UInt32, DWORD> g_npcAtkEnd;
	// o NPC esta a atacar (ou acabou ha pouco): nao pode bloquear
	bool NpcAttackBusy(UInt32 id, DWORD now)
	{
		// usa so o estado guardado pelo TickNpcSwings (esta funcao tambem corre em outras threads: nada de ler o jogo aqui)
		bool r = false;
		Lock();
		{
			std::map<UInt32, int>::iterator ap = g_npcAtkPrev.find(id);
			if(ap != g_npcAtkPrev.end() && ap->second == 1) r = true;
			std::map<UInt32, DWORD>::iterator it = g_npcAtkEnd.find(id);
			if(it != g_npcAtkEnd.end() && now - it->second < (DWORD)g_cfg.attackRecoverMs) r = true;
		}
		Unlock();
		return r;
	}
	void NpcExhaustNow(Actor * a, UInt32 id, DWORD now)
	{
		if(!a || !g_cfg.exhaustEnabled || !g_cfg.exhaustNpc) return;
		bool go = false;
		ActorStats s;
		if(!ReadActorStats(a, &s)) return;
		Lock();
		{
			PoiseState & st = FindOrCreate(id, ComputeMax(s), ComputeMaxPosture(s), now, !s.isPlayer && s.mass >= g_cfg.giantMass);
			if(now >= st.exhaustReadyAt && now >= st.bleedUntil && now >= st.lockUntil)
			{
				st.exhaustReadyAt = now + (DWORD)(g_cfg.exhaustCooldown * 1000.0f);
				st.exhaustUntil = now + (DWORD)(g_cfg.npcExhaustSeconds * 1000.0f);
				go = true;
			}
		}
		Unlock();
		if(!go) return;
		// v0.38.0: stagger de nivel 2 (como o jogador) e, depois, sem atacar durante NpcSeconds (eventos de ataque engolidos, como o poise quebrado)
		if(!(g_cfg.staggerMode == 1 && g_cfg.behavior && NativeStaggerSize((TESObjectREFR *)a, g_cfg.exhaustAnim, NULL))) SendStaggerEvent((TESObjectREFR *)a, 0x14, 7);
		float c = 0.0f, m = 0.0f;
		if(g_cfg.npcExhaustRecoverPct > 0.0f && ReadAV(a, 26, &c, &m))
		{
			const float target = m * g_cfg.npcExhaustRecoverPct / 100.0f;
			if(target > c) RestoreAV(a, 26, target - c);
		}
		_MESSAGE("EXHAUSTION (NPC) %08X: ran out of stamina swinging", id);
	}
	// v0.29.1: arma da mao direita de qualquer ator (peso e tipo); sem arma devolve 0/0
	void ReadActorRightHand(Actor * a, float * w, int * ty)
	{
		*w = 0.0f; *ty = 0;
		__try
		{
			if(!a || !a->processManager) return;
			TESForm * f = a->processManager->equippedObject[1];
			if(!f || f->formType != kFormType_Weapon) return;
			TESObjectWEAP * wp = (TESObjectWEAP *)f;
			*w = wp->weight.weight;
			const int t = (int)wp->type();
			*ty = (t >= 0 && t <= 8) ? t : (t == 9 ? 12 : 1);
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { *w = 0.0f; *ty = 0; }
	}
	float ActorRaceMass(Actor * a)
	{
		float m = 1.0f;
		__try { if(a && a->race && a->race->formType == kFormType_Race) m = a->race->data.mass; }
		__except(EXCEPTION_EXECUTE_HANDLER) { m = 1.0f; }
		return m;
	}
	// v0.30.0: criaturas e gigantes: depois de atacar/bloquear a estamina nao regenera durante a pausa e depois regenera so a CreatureRegenPercent (% da maxima por segundo).
	// A DLL guarda um "teto" por actor e, a cada imagem, devolve ao teto o que o motor regenerou a mais (sem Papyrus). Fora de combate (4 s sem ataque) larga-o.
	struct RegenHold { DWORD pauseUntil; DWORD lastSeen; DWORD lastT; float level; };
	std::map<UInt32, RegenHold> g_regenHold;
	void NoteRegenHold(Actor * a, UInt32 id, DWORD now, float level)
	{
		if(!a || g_cfg.creatureRegenPauseMs <= 0) return;
		Lock();
		if(g_regenHold.size() > 200) g_regenHold.clear();
		std::map<UInt32, RegenHold>::iterator f = g_regenHold.find(id);
		if(f == g_regenHold.end())
		{
			RegenHold r; r.lastT = now; r.level = level; r.pauseUntil = 0; r.lastSeen = now;
			f = g_regenHold.insert(std::make_pair(id, r)).first;
		}
		f->second.pauseUntil = now + (DWORD)g_cfg.creatureRegenPauseMs;
		f->second.lastSeen = now;
		f->second.level = level;
		Unlock();
	}
	void TickRegenHold(DWORD now)
	{
		if(g_regenHold.empty()) return;
		UInt32 ids[64]; RegenHold rh[64]; int n = 0;
		Lock();
		for(std::map<UInt32, RegenHold>::iterator it = g_regenHold.begin(); it != g_regenHold.end(); )
		{
			if((LONG)(now - it->second.lastSeen) > 4000) { g_regenHold.erase(it++); continue; }
			if(n < 64) { ids[n] = it->first; rh[n] = it->second; n++; }
			++it;
		}
		Unlock();
		for(int i = 0; i < n; i++)
		{
			Actor * a = ActorFromFormId(ids[i]);
			if(!a) continue;
			float c = 0.0f, m = 0.0f;
			if(!ReadAV(a, 26, &c, &m) || m <= 0.0f) continue;
			float dt = (float)(now - rh[i].lastT) / 1000.0f;
			if(dt < 0.0f || dt > 0.5f) dt = 0.0f;
			float lv = rh[i].level;
			if((LONG)(now - rh[i].pauseUntil) >= 0) { lv += m * g_cfg.creatureRegenPct / 100.0f * dt; if(lv > m) lv = m; }	// acabou a pausa: sobe devagar
			if(c < lv - 0.3f) lv = c;												// gastou mais: o teto desce com ele
			else if(c > lv + 0.3f)
			{
				if(c - lv > 0.5f * m) lv = c;										// subida enorme (pocao, efeito): aceita
				else RestoreAV(a, 26, lv - c);										// o motor regenerou a mais: devolve ao teto
			}
			Lock();
			{
				std::map<UInt32, RegenHold>::iterator f = g_regenHold.find(ids[i]);
				if(f != g_regenHold.end()) { f->second.level = lv; f->second.lastT = now; }
			}
			Unlock();
		}
	}
	// v0.30.0: kind vem do evento de animacao do proprio NPC no inicio do ataque: 0 = golpe normal, 1 = golpe forte, 2 = bash
	void NpcSwingCharge(Actor * a, UInt32 id, DWORD now, int kind)
	{
		float w = 10.0f; int t = 1;
		bool unarmedCreature = false;
		{
			float aw = 0.0f; int at = 0;
			ReadActorRightHand(a, &aw, &at);
			if(at > 0) { w = aw; t = at; }
			else
			{
				bool known = false;
				Lock();
				{
					std::map<UInt32, NpcWeapon>::iterator it = g_npcWeapon.find(id);
					if(it != g_npcWeapon.end()) { w = it->second.w; t = it->second.t; known = true; }
				}
				Unlock();
				if(!known || (t == 0 && w <= 0.0f)) unarmedCreature = true;	// sem arma equipada e sem arma conhecida: ataque natural
			}
		}
		if(t < 0 || t > 12) t = 1;
		float c = 0.0f, m = 0.0f;
		if(!ReadAV(a, 26, &c, &m) || m <= 0.0f) return;
		// v0.29.19: criaturas e gigantes (com ou sem clava) formam um so grupo: % fixa da estamina maxima
		const bool bigGroup = unarmedCreature || ActorRaceMass(a) >= g_cfg.giantMass;
		float cost = 0.0f;
		if(bigGroup && g_cfg.creatureSwingPct > 0.0f)
		{
			const float nP = g_cfg.creatureSwingPct, pP = (g_cfg.creaturePowerPct > 0.0f) ? g_cfg.creaturePowerPct : nP;
			const float pct = (kind == 1) ? pP : nP;	// bash de criatura/gigante = golpe normal
			cost = m * pct / 100.0f;
		}
		else
		{
			cost = WeightCost(w) * g_cfg.typeMult[t];
			if(!(cost > 0.0f)) return;
			if(g_cfg.npcSwingPct > 0.0f)
			{
				const float ref = WeightCost(10.0f);
				if(ref > 0.0f) cost = m * g_cfg.npcSwingPct / 100.0f * (cost / ref);
			}
			float f = 1.0f;
			if(kind == 1) f = g_cfg.npcPowerMult;
			else if(kind == 2) f = g_cfg.npcBashMult;
			if(f < 0.0f) f = 0.0f;
			cost *= f;
		}
		if(!(cost > 0.0f)) return;
		const float floorV = (g_cfg.npcStamFloorPct > 0.0f) ? m * g_cfg.npcStamFloorPct / 100.0f : 0.0f;
		float avail = c - floorV;
		if(avail < 0.0f) avail = 0.0f;
		const float take = (cost < avail) ? cost : avail;
		if(take > 0.0f) RestoreAV(a, 26, -take);
		if(bigGroup) NoteRegenHold(a, id, now, c - take);
		static volatile LONG nl = 0;
		if(g_cfg.diag && nl < 80) { InterlockedIncrement(&nl); _MESSAGE("npc swing: %08X weapon %.1f type %d kind %d%s -> %.1f stamina (%.0f -> %.0f)", id, w, t, kind, bigGroup ? " (creature/giant, regen paused)" : "", take, c, c - take); }
		if(c - take <= 0.5f) NpcExhaustNow(a, id, now);
	}
	Actor * ActorFromFormId(UInt32 id);
	// After a player parry: stamina may not exceed before + refund (+3% regen allowance). Logs before/peak/after to find stray refunds.
	void TickParryCap(DWORD now)
	{
		if(!g_parryCapUntil) return;
		Actor * pl = ActorFromFormId(0x14);
		if(!pl) { g_parryCapUntil = 0; return; }
		float c = 0.0f, m = 0.0f;
		if(!ReadAV(pl, 26, &c, &m)) return;
		if(c > g_parryCapPeak) g_parryCapPeak = c;
		if(c > g_parryCapVal) { RestoreAV(pl, 26, g_parryCapVal - c); c = g_parryCapVal; }
		if((LONG)(now - g_parryCapUntil) >= 0)
		{
			_MESSAGE("PARRY STAMINA: before %.0f, peak %.0f, cap %.0f, after %.0f (max %.0f)", g_parryBefore, g_parryCapPeak, g_parryCapVal, c, g_parryCapMax);
			g_parryCapUntil = 0;
		}
	}

	// v0.26.3 (Mode 0, DLL owns the block): a blocked hit on the player sends the same animation events Inpa's scripts use (blockHitStart, later blockHitStop)
	// so the block-hit animations of the player's graph play. Only behavior events through the animation graph; no engine addresses.
	DWORD g_blockReactStopAt = 0;

	// ---- v0.26.4: native sound (TESV.exe 1.9.32, same call sequence as Papyrus Sound.Play at 0x9172B0 and as the Valhalla Combat mod)
	// 0xB9A5D0 audio manager getter | 0xB9D1A0 build(handle, soundFormId, 0x10) | 0xB9A0F0 position(x,y,z) | 0xB9A2E0 node | 0xB99ED0 play
	struct SndHandle { UInt32 id; UInt8 ok; UInt8 pad[3]; UInt32 state; };
	int g_sndState = 0;	// 0 = not checked, 1 = ok, -1 = disabled (bytes do not match this executable)
	bool SndBytesMatch(UInt32 addr, const UInt8 * want, int n)
	{
		__try { return memcmp((const void *)addr, want, n) == 0; }
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	bool SndCheck()
	{
		if(g_sndState) return g_sndState > 0;
		static const UInt8 a0[] = { 0xA1, 0x08, 0xED, 0xB9, 0x01, 0xC3 };
		static const UInt8 a1[] = { 0x51, 0x56, 0x8B, 0xF1, 0x8B, 0x86 };
		static const UInt8 a2[] = { 0x8B, 0x09, 0x32, 0xC0, 0x83, 0xF9, 0xFF };
		static const UInt8 a3[] = { 0x57, 0x8B, 0xF9, 0x83, 0x3F, 0xFF };
		static const UInt8 a4[] = { 0x8B, 0x11, 0x32, 0xC0, 0x83, 0xFA, 0xFF };
		const bool ok = SndBytesMatch(0x00B9A5D0, a0, sizeof(a0)) && SndBytesMatch(0x00B9D1A0, a1, sizeof(a1)) && SndBytesMatch(0x00B9A0F0, a2, sizeof(a2)) &&
			SndBytesMatch(0x00B9A2E0, a3, sizeof(a3)) && SndBytesMatch(0x00B99ED0, a4, sizeof(a4));
		g_sndState = ok ? 1 : -1;
		_MESSAGE("native sound: executable check %s", ok ? "OK (all 5 functions match TESV.exe 1.9.32)" : "FAILED - native sound disabled");
		return ok;
	}
	int g_sndStage = 0;		// diagnostic: where the last PlaySoundAt stopped (0 = played)
	UInt32 g_sndHandleId = 0;
	bool PlaySoundAt(TESObjectREFR * ref, UInt32 soundId)
	{
		g_sndStage = 1; g_sndHandleId = 0xFFFFFFFF;
		if(!ref || !soundId || !SndCheck()) return false;
		__try
		{
			void * node = NULL;
			{
				void * fn = ReadVtblSlot((void *)ref, 0x70);	// virtual at +0x1C0: the 3D node (Sound.Play uses it)
				if(!fn) { g_sndStage = 2; return false; }
				typedef void * (__thiscall * NodeFn)(void *);
				node = ((NodeFn)fn)((void *)ref);
			}
			if(!node) { g_sndStage = 3; return false; }
			typedef void * (__cdecl * MgrFn)(void);
			typedef void (__thiscall * BuildFn)(void *, SndHandle *, UInt32, UInt32);
			typedef char (__thiscall * PosFn)(SndHandle *, float, float, float);
			typedef void (__thiscall * NodeSetFn)(SndHandle *, void *);
			typedef char (__thiscall * PlayFn)(SndHandle *);
			SndHandle h; h.id = 0xFFFFFFFF; h.ok = 0; h.pad[0] = h.pad[1] = h.pad[2] = 0; h.state = 0;
			void * mgr = ((MgrFn)0x00B9A5D0)();
			if(!mgr) { g_sndStage = 4; return false; }
			((BuildFn)0x00B9D1A0)(mgr, &h, soundId, 0x10);
			g_sndHandleId = h.id;
			if(!((PosFn)0x00B9A0F0)(&h, ref->pos.x, ref->pos.y, ref->pos.z)) { g_sndStage = 5; return false; }
			((NodeSetFn)0x00B9A2E0)(&h, node);
			((PlayFn)0x00B99ED0)(&h);
			g_sndStage = 0;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { g_sndStage = 6; return false; }
	}
	// form id of a record of NahIDWin.esp (local id -> load order index), 0 if not loaded
	UInt32 EspSoundId(UInt32 localId)
	{
		DataHandler * dh = *((DataHandler **)0x012E2CB8);
		if(!dh) return 0;
		const UInt32 n = dh->modList.loadedModCount;
		for(UInt32 i = 0; i < n && i < 0xFF; i++)
		{
			const ModInfo * mi = dh->modList.loadedMods[i];
			if(mi && _stricmp(mi->name, "NahIDWin.esp") == 0) return ((UInt32)i << 24) | (localId & 0x00FFFFFF);
		}
		return 0;
	}
	// same table the Papyrus DoParryFX used: shield 811, fist 812, dagger 813, mace / 2h axe 814, other 815
	void PlayBlockSound(bool parry, bool isPerfect)
	{
		if(!g_cfg.nativeSound || (!parry && !g_cfg.blockSound)) return;
		TESObjectREFR * pl = (TESObjectREFR *)Engine::Player();
		if(!pl) return;
		const UInt32 local = ParryCore::ResolveLocalSoundId(g_leftType, (int)g_plWeaponType, parry, parry && isPerfect);
		const bool ok = PlaySoundAt(pl, EspSoundId(local));
		static volatile LONG sl = 0;
		if(g_cfg.diag && InterlockedIncrement(&sl) <= 60) {
			TESForm * sf = LookupFormByID(EspSoundId(local));
			_MESSAGE("native sound: %s %08X -> %s (stage %d, handle %08X, form %s type %d)", parry ? "parry" : "block", EspSoundId(local), ok ? "played" : "FAILED", g_sndStage, (unsigned)g_sndHandleId, sf ? "found" : "NOT FOUND", sf ? (int)sf->formType : -1);
		}
	}
	bool SendPlayerAnimEvent(const char * ev, const char * why)
	{
		TESObjectREFR * pl = (TESObjectREFR *)Engine::Player();
		if(!pl || !ev || !ev[0]) return false;
		BSFixedString name(ev);
		void * holder = (UInt8 *)pl + 0x20;
		void * fn = ReadVtblSlot(holder, g_cfg.nativeSlot);
		if(!fn) return false;
		bool result = false;
		const bool ok = CallNotify(holder, fn, &name, &result);
		static volatile LONG rl = 0;
		if(g_cfg.diag && InterlockedIncrement(&rl) <= 80) _MESSAGE("BLOCK-REACT: '%s' on the player (%s): %s, graph returned %d", ev, why, ok ? "ok" : "CRASHED inside the call (caught)", result ? 1 : 0);
		return ok && result;
	}
	void EmitParryFX(bool isParry, bool isPerfect)
	{
		if(!g_messaging) return;
		static DWORD s_lastFxTick = 0;
		const DWORD now = GetTickCount();
		if(now - s_lastFxTick < 100 && !(isParry && isPerfect)) return;
		s_lastFxTick = now;
		EventDispatcher<PoiseModEvent> * d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		const char * tag = isParry ? (isPerfect ? "perfect" : "normal") : "block";
		const float explId = (float)(isParry ? (isPerfect ? 0xF39874 : 0x14D503) : 0x579A83);
		PoiseModEvent evn("NahIDWin_ParryFX", tag, explId, (TESForm *)Engine::Player());
		SafeSend(d, &evn);
	}
	void PlayerBlockReact(const char * why, bool isPerfect)
	{
		const bool isParry = (why[0] == 'p');
		const DWORD now = GetTickCount();
		static DWORD s_lastReactTick = 0;
		// v0.45.0: Let Maxsu/Dynamic Block Hit clips finish naturally (no forced blockHitStop when BlockReactStopMs <= 0).
		// On normal blocks, skip our blockHitStart if Skyrim already fired a native one recently so we do not double-trigger/restart the clip.
		const bool nativeRecent = (!isParry && g_lastNativeBlockHitTick && (now - g_lastNativeBlockHitTick < 350));
		const DWORD minGap = isParry ? 200u : 350u;
		if(g_cfg.blockReact && !nativeRecent && (now - s_lastReactTick >= minGap))
		{
			s_lastReactTick = now;
			SendPlayerAnimEvent(g_cfg.blockHitEvent, why);
			if(g_cfg.blockReactStopMs > 0)
				g_blockReactStopAt = now + (DWORD)(g_cfg.blockReactStopMs > 50 ? g_cfg.blockReactStopMs : 50);
		}
		PlayBlockSound(isParry, isPerfect);
		// Efeito visual apenas no parry; bloqueio normal nao tem faiscas.
		if(isParry) EmitParryFX(true, isPerfect);
	}
	void TickBlockReact(DWORD now)
	{
		if(!g_blockReactStopAt || (LONG)(now - g_blockReactStopAt) < 0) return;
		g_blockReactStopAt = 0;
		SendPlayerAnimEvent(g_cfg.blockHitStopEvent, "end");
	}


	// ---- v0.29.1: inimigos proximos (hostis, vivos, na celula do jogador) entram no controlo de estamina mesmo sem ainda terem acertado ----
	std::set<UInt32> g_swingIds;
	int ScanNearbyHostiles(UInt32 * out, int maxN)
	{
		int n = 0;
		__try
		{
			PlayerCharacter * pl = Engine::Player();
			if(!pl || !pl->parentCell) return 0;
			TESObjectREFR ** arr = pl->parentCell->objectList.arr.entries;
			const UInt32 cnt = pl->parentCell->objectList.count;
			if(!arr) return 0;
			float rad = g_cfg.npcSwingRange; if(rad > 2500.0f) rad = 2500.0f;
			const float px = pl->pos.x, py = pl->pos.y;
			for(UInt32 i = 0; i < cnt && i < 8000 && n < maxN; i++)
			{
				TESObjectREFR * r = arr[i];
				if(!r || r == (TESObjectREFR *)pl || r->formType != kFormType_Character) continue;
				const float dx = r->pos.x - px, dy = r->pos.y - py;
				if(dx * dx + dy * dy > rad * rad) continue;
				Actor * a = (Actor *)r;
				if(a->flags1 & Actor::kFlags_IsPlayerTeammate) continue;
				if(Engine::LifeState(a) != 0) continue;
				if(!CALL_MEMBER_FN(a, IsHostileToActor)((Actor *)pl)) continue;
				out[n++] = (UInt32)r->formID;
			}
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { }
		return n;
	}
	void TickNpcSwings(DWORD now)
	{
		static DWORD last = 0;
		if(!g_cfg.npcGuardRules || now - last < 60) return;	// v0.30.0: so serve a regra "NPC ocupado nao bloqueia"; o custo vem dos eventos (TickNpcSwingEvents)
		last = now;
		if(g_cfg.npcScanMs > 0)
		{
			static DWORD lastScan = 0;
			if(now - lastScan >= (DWORD)g_cfg.npcScanMs)
			{
				lastScan = now;
				UInt32 sc[96];
				const int sn = ScanNearbyHostiles(sc, 96);
				Lock();
				g_swingIds.clear();
				for(int k = 0; k < sn; k++) g_swingIds.insert(sc[k]);
				Unlock();
			}
		}
		UInt32 ids[320]; int n = 0;
		Lock();
		for(std::set<UInt32>::iterator it = g_combatants.begin(); it != g_combatants.end() && n < 224; ++it) ids[n++] = *it;
		for(std::set<UInt32>::iterator it = g_swingIds.begin(); it != g_swingIds.end() && n < 320; ++it) if(g_combatants.find(*it) == g_combatants.end()) ids[n++] = *it;
		Unlock();
		for(int i = 0; i < n; i++)
		{
			const int as = ReadAttackState(ids[i]);
			if(as < 0) continue;
			const bool attacking = (as == 1 || as == 2);
			bool start = false;
			Lock();
			{
				int & prev = g_npcAtkPrev[ids[i]];
				if(attacking && prev == 0) start = true;
				if(!attacking && prev == 1) { if(g_npcAtkEnd.size() > 600) g_npcAtkEnd.clear(); g_npcAtkEnd[ids[i]] = now; }
				prev = attacking ? 1 : 0;
				if(g_npcAtkPrev.size() > 600) g_npcAtkPrev.clear();
			}
			Unlock();
			(void)start;
		}
	}

	// v0.30.0: paga o golpe dos NPC que os eventos de animacao anunciaram (corre no ciclo do mod, nao na thread da animacao)
	bool NpcSwingEligible(Actor * a, PlayerCharacter * pc);
	void TickNpcSwingEvents(DWORD now)
	{
		if(g_swingEvents.empty()) return;
		NpcSwingEv ev[48]; int n = 0;
		Lock();
		for(size_t i = 0; i < g_swingEvents.size() && n < 48; i++) ev[n++] = g_swingEvents[i];
		g_swingEvents.clear();
		Unlock();
		PlayerCharacter * pc = Engine::Player();
		for(int i = 0; i < n; i++)
		{
			Actor * a = ActorFromFormId(ev[i].id);
			if(!a || !pc) continue;
			const bool ok = NpcSwingEligible(a, pc);
			if(ok) NpcSwingCharge(a, ev[i].id, now, ev[i].kind);
		}
	}

	// v0.30.0: vigia de recuperacao. Se o NPC devia ter levantado do bleedout ha mais de 1,5 s (o script que o levantava perdeu-se: save, carga, Papyrus lento)
	// a DLL pede ao Papyrus uma unica vez que o levante. Evita o NPC parado sem atacar ate levar outro stagger.
	bool ActorAliveSafe(Actor * a)
	{
		__try { return Engine::LifeState(a) == 0; } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	bool NpcSwingEligible(Actor * a, PlayerCharacter * pc)
	{
		__try
		{
			const float dx = a->pos.x - pc->pos.x, dy = a->pos.y - pc->pos.y;
			return !(a->flags1 & Actor::kFlags_IsPlayerTeammate) && Engine::LifeState(a) == 0 && dx * dx + dy * dy <= g_cfg.npcSwingRange * g_cfg.npcSwingRange;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	void SendSimpleEvent(const char * name, float num, TESForm * form)
	{
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PoiseModEvent evn(name, "", num, form);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}
	void TickRecover(DWORD now)
	{
		static DWORD last = 0;
		if(now - last < 300) return;
		last = now;
		UInt32 ids[16]; int n = 0;
		Lock();
		for(StateMap::iterator it = g_states.begin(); it != g_states.end() && n < 16; ++it)
		{
			if(it->first == 0x14) continue;
			PoiseState & st = it->second;
			if(st.bleedUntil && st.recoverFor != st.bleedUntil && (LONG)(now - (st.bleedUntil + 1500)) >= 0) { st.recoverFor = st.bleedUntil; ids[n++] = it->first; }
		}
		Unlock();
		for(int i = 0; i < n; i++)
		{
			Actor * a = ActorFromFormId(ids[i]);
			if(!a) continue;
			if(!ActorAliveSafe(a)) continue;
			static volatile LONG rl = 0;
			if(g_cfg.diag && rl < 12) { InterlockedIncrement(&rl); _MESSAGE("recover watchdog: %08X should be standing, asking the bridge to stand it up", ids[i]); }
			SendSimpleEvent("NahIDWin_Recover", 0.0f, (TESForm *)a);
		}
	}

	// v0.30.0: interruptor unico. Quando o estado efectivo muda (menu, Inpa, save novo) a DLL liga ou desliga TUDO de uma vez, sem precisar de gravar e carregar.
	volatile LONG g_modLast = -1;
	void ModOffCleanup()
	{
		ClearStates("mod off");
		Lock();
		g_regenHold.clear(); g_mom.clear(); g_swingEvents.clear(); g_swingEvLast.clear(); g_npcAtkPrev.clear(); g_npcAtkEnd.clear(); g_lockJobs.clear();
		Unlock();
		RestoreAllGMST();
	}
	bool PlayerInCombatNow()
	{
		bool c = false;
		PlayerCharacter * pl = Engine::Player();
		if(!pl) return false;
		__try { c = ((Actor *)pl)->IsInCombat(); } __except(EXCEPTION_EXECUTE_HANDLER) { c = false; }
		return c;
	}
	// v0.33.0: abre/fecha a porta de combate; ao fechar apaga os estados dos NPCs (postura, marca de execucao) e repoe os GMST de combate.
	void CombatGateTick(DWORD now)
	{
		if(!g_cfg.combatGate) return;
		if(PlayerInCombatNow())
		{
			const bool wasClosed = (g_combatOpen == 0);
			MarkCombat(now);
			if(wasClosed) { ApplyStaminaGMST(); g_regenResend = 1; _MESSAGE("COMBAT GATE opened (player in combat)"); }
		}
		if(g_combatOpen && (LONG)(now - g_combatUntil) >= 0)
		{
			InterlockedExchange(&g_combatOpen, 0);
			int n = 0;
			Lock();
			for(StateMap::iterator it = g_states.begin(); it != g_states.end(); )
			{
				if(it->first != 0x14 && !it->second.isPl) { g_states.erase(it++); n++; }
				else ++it;
			}
			Unlock();
			MomentumReset();
			ApplyStaminaGMST(); g_regenResend = 1;
			_MESSAGE("COMBAT GATE closed: %d NPC states cleared, combat-only stamina settings restored, vanilla stagger no longer suppressed", n);
		}
	}
	void ModSwitchTick(DWORD now)
	{
		if(!g_dataLoaded || !g_settleUntil || (LONG)(now - g_settleUntil) < 0) return;	// so depois de carregar um save e de ele assentar
		CombatGateTick(now);
		const LONG cur = ModOn() ? 1 : 0;
		if(InterlockedExchange(&g_modLast, cur) == cur) return;
		_MESSAGE("MOD SWITCH: %s (everything is %s now)", cur ? "ON" : "OFF", cur ? "applied" : "restored and stopped");
		if(cur)
		{
			ApplyHealthGMST(); ApplyResistGMST(); ApplyStaminaGMST();
			g_regenResend = 1;
		}
		else ModOffCleanup();
		SendSimpleEvent("NahIDWin_Switch", (float)cur, (TESForm *)Engine::Player());
	}

	// ---- v0.29.2: execucao pelo modo do menu. Gigantes/chefes/dragoes: dano grande quando o jogador acerta. Sem relogio: nada acontece sem um golpe do jogador. ----
	void TickLockJobs(DWORD now)
	{
		UInt32 ids[32]; int n = 0;
		Lock();
		for(std::map<UInt32, LockJob>::iterator it = g_lockJobs.begin(); it != g_lockJobs.end(); )
		{
			StateMap::iterator s = g_states.find(it->first);
			const bool keep = (s != g_states.end()) && (LONG)(now - s->second.lockUntil) < 0 && now >= s->second.bleedUntil;
			if(!keep) { g_lockJobs.erase(it++); continue; }
			if((LONG)(now - it->second.nextAt) >= 0 && n < 32) ids[n++] = it->first;
			++it;
		}
		Unlock();
		for(int i = 0; i < n; i++)
		{
			Actor * a = ActorFromFormId(ids[i]);
			bool ok = false, drop = false;
			int jt = 0; UInt32 jatk = 0;
			Lock();
			{ std::map<UInt32, LockJob>::iterator jf = g_lockJobs.find(ids[i]); if(jf != g_lockJobs.end()) { jt = jf->second.tier; jatk = jf->second.atk; } }
			Unlock();
			if(!a || Engine::LifeState(a) != 0) drop = true;
			else if(jt > 0 && g_cfg.behavior)
			{
				TESObjectREFR * atkRef = NULL;
				if(jatk) { TESForm * af = LookupFormByID(jatk); if(af && af->formType == kFormType_Character) atkRef = (TESObjectREFR *)af; }
				ok = NativeStaggerTier((TESObjectREFR *)a, jt, atkRef) || NativeStagger((TESObjectREFR *)a);
			}
			else ok = NativeStagger((TESObjectREFR *)a);
			Lock();
			std::map<UInt32, LockJob>::iterator it = g_lockJobs.find(ids[i]);
			if(it != g_lockJobs.end())
			{
				if(drop) g_lockJobs.erase(it);
				else if(ok) { it->second.fails = 0; it->second.nextAt = now + (DWORD)g_cfg.lockRepeatMs; }
				else if(++it->second.fails > g_cfg.lockMaxRetries) g_lockJobs.erase(it);
				else it->second.nextAt = now + (DWORD)g_cfg.lockRetryMs;
			}
			Unlock();
		}
	}

	// v0.29.16 (M2): reenvia o blockStart quando um stagger do jogador acabou e o botao do bloqueio continua premido.
	bool AnyMenuOpen();
	void TickBlockResend(DWORD now)
	{
		const DWORD at = g_blockResendAt;
		if(!at || (LONG)(now - at) < 0) return;
		g_blockResendAt = 0;
		if(!g_cfg.blockResend || !g_blockHeld || !ModOn() || AnyMenuOpen()) return;
		if(g_playerBrokenUntil && (LONG)(now - g_playerBrokenUntil) < 0) return;	// postura quebrada: sem bloqueio
		PlayerCharacter * p = Engine::Player();
		if(!p || Engine::LifeState((Actor *)p) != 0 || !((Actor *)p)->actorState.IsWeaponDrawn()) return;
		BSFixedString name("blockStart");
		void * holder = (UInt8 *)p + 0x20;
		void * fn = ReadVtblSlot(holder, g_cfg.nativeSlot);
		if(!fn) return;
		bool result = false;
		const bool ok = CallNotify(holder, fn, &name, &result);
		static volatile LONG rl = 0;
		if(g_cfg.diag && InterlockedIncrement(&rl) <= 15) _MESSAGE("M2: stagger ended with block held -> blockStart re-sent (%s, accepted=%d)", ok ? "ok" : "CRASHED (caught)", result ? 1 : 0);
	}

	// ------------------------------------------------------------------ teclas: bloqueio (parry) e furia
	bool AnyMenuOpen()
	{
		MenuManager * mm = MenuManager::GetSingleton();
		if(!mm) return true;
		static const char * names[] = { "Console", "Journal Menu", "InventoryMenu", "MagicMenu", "ContainerMenu", "BarterMenu", "GiftMenu", "MapMenu", "StatsMenu",
			"TweenMenu", "Book Menu", "Dialogue Menu", "Lockpicking Menu", "Sleep/Wait Menu", "Loading Menu", "MainMenu", "FavoritesMenu", "Crafting Menu",
			"Training Menu", "RaceSex Menu", "MessageBoxMenu", "Console Native UI Menu" };
		for(int i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
		{
			BSFixedString n(names[i]);
			if(mm->IsMenuOpen(&n)) return true;
		}
		return false;
	}

	void OnBlockDown()
	{
		const DWORD now = GetTickCount();
		ParryCore::OnBlockPressed(0x14, now, BuildParryConfig());
		if(InterlockedExchange(&g_blockHeld, 1) != 0) return;
		g_blockUpTick = 0;
		g_blockDownTick = now;	// novo clique = nova janela de parry
	}

	void OnBlockUp()
	{
		const DWORD now = GetTickCount();
		ParryCore::OnBlockReleased(0x14, now);
		g_blockUpTick = now;
		InterlockedExchange(&g_blockHeld, 0);
	}

	// v0.31.0: execucao por tecla. A tecla Ativar (E) executa o alvo com a postura quebrada que estiver mais perto (se o golpe seguinte nao a fez).
	// Usa o mesmo caminho da execucao pareada (Kokusen) e, em gigantes, o script de execucao. Sem objetos com destrutor: __try nos ajudantes.
	bool ExecKeyActorPos(UInt32 id, float * x, float * y, float * z)
	{
		__try
		{
			TESForm * f = LookupFormByID(id);
			if(!f || f->formType != kFormType_Character) return false;
			Actor * a = (Actor *)f;
			*x = a->pos.x; *y = a->pos.y; *z = a->pos.z;
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	TESForm * ExecKeyForm(UInt32 id)
	{
		__try
		{
			TESForm * f = LookupFormByID(id);
			if(f && f->formType == kFormType_Character) return f;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { }
		return NULL;
	}
	bool ExecKeyBoss(UInt32 id)
	{
		__try
		{
			TESForm * f = LookupFormByID(id);
			if(!f || f->formType != kFormType_Character) return false;
			return IsBossActor((Actor *)f);
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}
	void TryExecuteKey()
	{
		PlayerCharacter * p = Engine::Player();
		if(!p) return;
		const DWORD now = GetTickCount();
		UInt32 ids[16];
		int n = 0;
		Lock();
		for(StateMap::iterator it = g_states.begin(); it != g_states.end() && n < 16; ++it)
		{
			const PoiseState & st = it->second;
			if(!st.isPl && it->first != 0x14 && (LONG)(st.bleedUntil - now) > 0 && now >= st.invulnUntil && (st.lastExec == 0 || now - st.lastExec > 4000)) ids[n++] = it->first;
		}
		Unlock();
		UInt32 best = 0;
		float bestD = g_cfg.execKeyRange * g_cfg.execKeyRange;
		const float px = p->pos.x, py = p->pos.y, pz = p->pos.z;
		for(int i = 0; i < n; i++)
		{
			float x = 0.0f, y = 0.0f, z = 0.0f;
			if(!ExecKeyActorPos(ids[i], &x, &y, &z)) continue;
			const float d2 = (x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz);
			if(d2 > bestD) continue;
			bestD = d2; best = ids[i];
		}
		if(!best) return;
		bool big = false, bossP1 = false;
		Lock();
		{
			StateMap::iterator ib = g_states.find(best);
			if(ib != g_states.end()) { big = ib->second.big; bossP1 = (ib->second.bossUsed == 0); }
		}
		Unlock();
		if(bossP1 && ExecKeyBoss(best)) return;	// o chefe so e executavel depois de gastar a 1a vida
		TESForm * f = ExecKeyForm(best);
		if(!f) return;
		float hc = 0.0f, hm = 0.0f;
		ReadAV((Actor *)f, 24, &hc, &hm);
		if(hc <= 0.0f)	// v0.33.0: alvo ja morto: o E nao faz nada e o estado dele e apagado
		{
			Lock(); g_states.erase(best); Unlock();
			return;
		}
		Lock();
		{
			StateMap::iterator ie = g_states.find(best);
			if(ie != g_states.end()) { ie->second.lastExec = now; ie->second.lethalUntil = 0; ie->second.lethalFrom = 0; }
		}
		Unlock();
		g_execAtk = 0x14;
		_MESSAGE("execute key: Activate pressed near posture-broken %08X", best);
		SendExecuteEvent((TESObjectREFR *)f, (big && !g_cfg.execBigKill) ? "script" : "kokusen", hc, hm);
	}

	void OnInput(InputEvent * first)
	{
		ModSwitchTick(GetTickCount());
		if(!ModOn()) return;		// v0.30.0: mod desligado = nao le teclas nem escreve no log
		InputStringHolder * strings = InputStringHolder::GetSingleton();
		for(InputEvent * ev = first; ev; ev = ev->next)
		{
			if(ev->eventType != InputEvent::kEventType_Button) continue;
			ButtonEvent * be = (ButtonEvent *)ev;
			// O campo flags e tratado pelo motor como float value (1.0 premido, 0.0 solto).
			float value = 0.0f;
			memcpy(&value, &be->flags, sizeof(value));
			const bool down = (value != 0.0f) && (be->timer == 0.0f);
			const bool up = (value == 0.0f) && (be->timer != 0.0f);
			const BSFixedString * control = ev->GetControlID();
			const char * id = control ? control->data : NULL;
			const bool isBlockStart = control && strings && (*control == strings->blockStart);
			const bool isBlockStop = control && strings && (*control == strings->blockStop);
			const bool isLeftAttack = control && strings && (*control == strings->leftAttack);
			const bool isLegacyBlockControl = id && strcmp(id, "Left Attack/Block") == 0;
			if(isBlockStart || isBlockStop || isLeftAttack || isLegacyBlockControl)
			{
				if(g_cfg.diag && (down || up) && InterlockedIncrement(&g_blockInputLogCount) <= 40)
					_MESSAGE("block input: control=%s value=%.1f held=%.3f device=%d down=%d up=%d", id ? id : "(null)", value, be->timer, (int)ev->deviceType, down ? 1 : 0, up ? 1 : 0);
				if(isBlockStart || ((isLeftAttack || isLegacyBlockControl) && down)) OnBlockDown();
				else if(isBlockStop || ((isLeftAttack || isLegacyBlockControl) && up)) OnBlockUp();
			}
			else if(down && g_cfg.execKey && g_cfg.execEnabled && id && strcmp(id, "Activate") == 0 && !AnyMenuOpen())
			{
				TryExecuteKey();
			}
		}
	}

	class InputSink : public BSTEventSink<InputEvent>
	{
	public:
		virtual EventResult ReceiveEvent(InputEvent ** evn, InputEventDispatcher * dispatcher)
		{
			__try
			{
				if(evn && *evn && !KhaosHost::IsMenuOpen()) OnInput(*evn);
			}
			__except(EXCEPTION_EXECUTE_HANDLER)
			{
				InterlockedIncrement(&g_faults);
			}
			return kEvent_Continue;
		}
	};
	InputSink g_inputSink;

	// ------------------------------------------------------------------ funcoes nativas para o Papyrus
	// Compatibilidade com o Papyrus antigo: com NativeEquipment=1 o equipamento e lido pela DLL e estas tres chamadas nao fazem nada.
	void N_SetLeftType(StaticFunctionTag *, SInt32 t) { if(!g_cfg.nativeEquip) g_leftType = t; }
	void N_SetWornScore(StaticFunctionTag *, float sc)
	{
		if(g_cfg.nativeEquip) return;
		const float old = g_wornScore;
		g_wornScore = sc;
		if(old < 0.0f || sc > old + 0.02f || sc < old - 0.02f) _MESSAGE("worn armor score (per piece) = %.2f -> player defense class %d (mid %.2f, heavy %.2f, mode %d)", sc, ArmorClass(0.0f, true), g_cfg.wornScoreMid, g_cfg.wornScoreHeavy, g_cfg.wornMode);
	}
	void N_SetWornWeight(StaticFunctionTag *, float w)
	{
		if(g_cfg.nativeEquip) return;
		const float old = g_wornWeight;
		g_wornWeight = w;
		if(old < 0.0f || w > old + 0.5f || w < old - 0.5f) _MESSAGE("worn armor weight (body+head+hands+feet) = %.1f -> player defense class %d (mid %.0f, heavy %.0f)", w, ArmorClass(0.0f, true), g_cfg.wornWeightMid, g_cfg.wornWeightHeavy);
	}
	void N_ScriptReady(StaticFunctionTag *)
	{
		InterlockedIncrement(&g_scriptReady);
		_MESSAGE("papyrus: NahIDWinBridge script started and registered for NahIDWin_Stagger (#%d)", (int)g_scriptReady);
	}

	void N_SetLivesUsed(StaticFunctionTag *, SInt32 n)
	{
		if(n < 0) n = 0;
		if(n > 2) n = 2;
		g_livesUsed = n;
		_MESSAGE("papyrus: extra lives used set to %d", (int)n);
		SyncEssential();
	}
	// v0.29.3: magnitude e direccao do stagger (modelo Maxsu) do evento "packed"; -1 = sem modelo para este tipo
	float N_StaggerMag(StaticFunctionTag *, SInt32 packed)
	{
		const LONG seq = (packed >> 3) & 0x1FFFFF;
		float r = -1.0f;
		Lock();
		if(g_sentSeq[seq & 63] == seq) r = g_sentMag[seq & 63];
		Unlock();
		return r;
	}
	float N_StaggerDir(StaticFunctionTag *, SInt32 packed)
	{
		const LONG seq = (packed >> 3) & 0x1FFFFF;
		float r = -1.0f;
		Lock();
		if(g_sentSeq[seq & 63] == seq) r = g_sentDir[seq & 63];
		Unlock();
		return r;
	}
	// v0.29.5: formID de quem executa (o jogador ou um seguidor); o Papyrus recebe o numero com sinal e usa Game.GetForm
	SInt32 N_ExecAttacker(StaticFunctionTag *) { return (SInt32)g_execAtk; }
	void N_Ack(StaticFunctionTag *, SInt32 packed)
	{
		const DWORD now = GetTickCount();
		const LONG seq = (packed >> 3) & 0x1FFFFF;
		InterlockedIncrement(&g_acks);
		InterlockedExchange(&g_sinceAck, 0);
		Lock();
		if(g_sentSeq[seq & 63] == seq)
		{
			const DWORD lat = now - g_sentTick[seq & 63];
			g_latSum += lat; g_latCount++;
			if(lat > g_latMax) g_latMax = lat;
			{ const int k = packed & 7; g_latKSum[k] += lat; g_latKN[k]++; if(lat > g_latKMax[k]) g_latKMax[k] = lat; }
			if(g_cfg.diag && g_cfg.logHitsMax > 0) _MESSAGE("papyrus: stagger #%d answered after %d ms (tier %d)", (int)seq, (int)lat, (int)(packed & 7));
		}
		Unlock();
		WriteSummary(now, false);
	}

	float N_GetBleedSeconds(StaticFunctionTag *)
	{
		return g_cfg.bleedSeconds;
	}

	// Armadura do jogador (0 se nao conseguir ler).
	float PlayerArmor()
	{
		PlayerCharacter * p = Engine::Player();
		if(!p) return 0.0f;
		ActorStats s;
		if(!ReadActorStats((Actor *)p, &s)) return 0.0f;
		return s.armor;
	}

	// ---- v0.28.0 Etapa C: custo do golpe do jogador calculado e cobrado pela DLL
	void SendExhaustEvent()
	{
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PlayerCharacter * p = Engine::Player();
		if(!p) return;
		PoiseModEvent evn("NahIDWin_Exhaust", "", 0.0f, (TESForm *)p);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// v0.29.12: regeneracao calculada pela DLL; o Papyrus so escreve o valor quando ele muda (numArg = % de StaminaRateMult, tag "x" = exausto)
	void SendRegenEvent(float rate, bool exhausted)
	{
		EventDispatcher<PoiseModEvent> * d = NULL;
		if(g_messaging) d = (EventDispatcher<PoiseModEvent> *)g_messaging->GetEventDispatcher(SKSEMessagingInterface::kDispatcher_ModEvent);
		if(!d) return;
		PlayerCharacter * p = Engine::Player();
		if(!p) return;
		PoiseModEvent evn("NahIDWin_Regen", exhausted ? "x" : "", rate, (TESForm *)p);
		if(!SafeSend(d, &evn)) InterlockedIncrement(&g_faults);
	}

	// Arma na mao (0 esquerda, 1 direita): peso e codigo de tipo do Papyrus (GetEquippedItemType).
	void ReadPlayerHand(int hand, float * w, int * ty)
	{
		*w = 0.0f; *ty = 0;
		__try
		{
			PlayerCharacter * pl = Engine::Player();
			if(!pl) return;
			Actor * a = (Actor *)pl;
			if(!a->processManager) return;
			TESForm * f = a->processManager->equippedObject[hand];
			if(!f) return;
			if(f->formType == kFormType_Weapon)
			{
				TESObjectWEAP * wp = (TESObjectWEAP *)f;
				*w = wp->weight.weight;
				const int t = (int)wp->type();
				*ty = (t >= 0 && t <= 8) ? t : (t == 9 ? 12 : 1);
			}
			else if(f->formType == kFormType_Armor)
			{
				*w = ((TESObjectARMO *)f)->weight.weight;
				*ty = 10;
			}
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { }
	}

	float N_GetSwingCost(StaticFunctionTag *, SInt32 mode, SInt32 rightType, float weight);
	bool N_TryExhaust(StaticFunctionTag *);
	void N_SelfPoise(StaticFunctionTag *, bool heavy);

	// ev: nome do evento de ENTRADA do grafo (attackStart*, attackPowerStart*, bashStart, bashPowerStart). Chamado so para o jogador.
	void PlayerSwingCore(int mode, bool left, const char * ev);
	// NativeSwing=1: pelo evento de ENTRADA do grafo (o clique). NativeSwing=2 (padrao): pelo evento real da animacao, via N_SwingEvent.
	void NativePlayerSwing(const char * ev)
	{
		int mode;
		bool left = false;
		if(_strnicmp(ev, "attackPowerStart", 16) == 0) { mode = 1; left = strstr(ev, "LeftHand") != NULL; }
		else if(_strnicmp(ev, "attackStart", 11) == 0 && !strstr(ev, "Release")) { mode = 0; left = strstr(ev, "LeftHand") != NULL; }
		else if(_stricmp(ev, "bashStart") == 0 || _stricmp(ev, "bashPowerStart") == 0) mode = 2;
		else return;
		PlayerSwingCore(mode, left, ev);
	}

	void PlayerSwingCore(int mode, bool left, const char * ev)
	{
		if(!ModOn()) return;
		PlayerCharacter * pl = Engine::Player();
		if(!pl) return;
		float w, wR; int ty, tyR;
		ReadPlayerHand(1, &wR, &tyR);
		if(mode == 2) { int tl; ReadPlayerHand(0, &w, &tl); ty = tyR; }
		else if(left) ReadPlayerHand(0, &w, &ty);
		else { w = wR; ty = tyR; }
		static DWORD lastTick = 0;
		static float lastPaid = 0.0f;
		const DWORD now = GetTickCount();
		if(mode == 1) g_powerIntent = 0;
		float cost = N_GetSwingCost(NULL, mode, ty, w);
		if(cost > 0.0f && mode == 1 && lastTick && now - lastTick < 400)
			cost = (cost > lastPaid) ? cost - lastPaid : 0.0f;	// o jogo mandou o ataque normal e logo o forte: so falta a diferenca
		if(mode == 0 && cost > 0.0f) { lastTick = now; lastPaid = cost; }
		else if(mode != 0) { lastTick = 0; lastPaid = 0.0f; }
		static volatile LONG seen = 0;
		if(InterlockedIncrement(&seen) == 1) _MESSAGE("native swing: first player swing charged by the DLL (event %s)", ev);
		else if(g_cfg.diag && seen < 60) _MESSAGE("native swing: %s hand %d weight %.1f type %d -> %.1f", ev, left ? 0 : 1, w, ty, cost);
		bool unpaid = false;	// v0.29.1: o golpe so custa poise se a estamina nao chegava para o pagar
		if(cost > 0.0f)
		{
			{ float c0 = 1.0f, m0 = 0.0f; if(ReadAV((Actor *)pl, 26, &c0, &m0) && c0 < cost) unpaid = true; }
			RestoreAV((Actor *)pl, 26, -cost);
			float cur = 1.0f, mx = 0.0f;
			if(ReadAV((Actor *)pl, 26, &cur, &mx) && cur <= 0.0f && !g_playerExhausted)
			{
				if(N_TryExhaust(NULL)) SendExhaustEvent();
			}
		}
		if(g_playerExhausted && unpaid) N_SelfPoise(NULL, mode == 1);
	}

	// Custo de estamina de um golpe do jogador. mode: 0 balanco normal, 1 golpe forte, 2 golpe de escudo.
	// rightType: codigo do Papyrus (GetEquippedItemType). Devolve 0 se estiver desligado.
	float N_GetSwingCost(StaticFunctionTag *, SInt32 mode, SInt32 rightType, float weight)
	{
		g_lastSwingTick = GetTickCount();
		if(!ModOn() || !g_cfg.stamEnabled || g_cfg.swingCostPlayer <= 0.0f) return 0.0f;
		const DWORD now = GetTickCount();
		if(mode == 0 && g_powerIntent && now - g_powerIntent < 1500) { mode = 1; g_powerIntent = 0; }	// golpe forte visto pelo gancho
		if(mode == 0 && now < g_powerUntil) return 0.0f;	// o golpe forte ja pagou
		int ty = rightType;
		if(ty < 0 || ty > 12) ty = 1;
		float c;
		if(g_cfg.newCost)
		{
			// v0.23: custo pelo peso: (base + peso x fator) x tipo; forte x PowerMult; bash (peso do escudo) x BashWeightMult
			if(mode == 2) c = WeightCost(weight) * g_cfg.bashMult2;
			else
			{
				c = WeightCost(weight) * g_cfg.typeMult[ty];
				if(mode == 1) { c *= g_cfg.powerMult2; g_powerUntil = now + 1500; }
			}
		}
		else
		{
			c = g_cfg.swingCostPlayer * g_cfg.typeMult[ty];
			if(mode == 1) { c = g_cfg.swingCostPlayer * g_cfg.typeMult[ty] * g_cfg.powerOwnCost; g_powerUntil = now + 1500; }
			else if(mode == 2) c = g_cfg.swingCostPlayer * g_cfg.bashCostMult;
			c *= 1.0f + (PlayerArmor() / 100.0f) * g_cfg.armorCostFactor;
		}
		if(!(c > 0.0f && c < 10000.0f)) c = 0.0f;
		static volatile LONG costLogged = 0;
		if(g_cfg.diag && costLogged < 200) { InterlockedIncrement(&costLogged); _MESSAGE("swing cost: mode=%d weaponType=%d weight=%.1f -> %.1f stamina", mode, rightType, weight, c); }
		return c;
	}

	// v0.29.0: o Papyrus so avisa que o golpe aconteceu (evento real da animacao); a DLL faz o resto. kind: 0 direita, 1 esquerda, 2 bash.
	void N_SwingEvent(StaticFunctionTag *, SInt32 kind)
	{
		if(g_cfg.nativeSwing != 2) return;
		__try
		{
			PlayerSwingCore(kind == 2 ? 2 : 0, kind == 1, kind == 2 ? "bashStart(anim)" : (kind == 1 ? "weaponLeftSwing(anim)" : "weaponSwing(anim)"));
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { InterlockedIncrement(&g_faults); }
	}

	// Regeneracao de estamina do jogador em % (100 = normal). A armadura abranda.
	float N_GetRegenPercent(StaticFunctionTag *)
	{
		if(!g_cfg.stamEnabled || !g_cfg.armorRegenEnabled) return -1.0f;	// -1 = nao mexer na regeneracao
		float r = 100.0f / (1.0f + (PlayerArmor() / 100.0f) * g_cfg.armorRegenFactor);
		return (r < 10.0f) ? 10.0f : r;
	}

	// Regeneracao de estamina do jogador (% para StaminaRateMult, -1 = nao mexer), com combate:
	// exausto = 0; ha pouco bateu = 0 (tem de parar); a segurar o bloqueio = mais lenta; em combate = mais rapida.
	volatile LONG g_playerExhausted = 0;
	volatile DWORD g_selfLockUntil = 0;	// v0.38.0: o self poise break prende o ataque ate aqui
	volatile DWORD g_exhStartTick = 0;
	volatile DWORD g_lastExhSwing = 0;	// ultimo golpe dado exausto (v0.25.5)
	float N_GetCombatRegen(StaticFunctionTag *, bool inCombat)
	{
		if(!ModOn() || !g_cfg.stamEnabled) return -1.0f;
		const DWORD now = GetTickCount();
		RefreshWornFromGame(now);		// v0.28.0: o equipamento e lido aqui (uma vez por ciclo), nao pelo Papyrus
		if(g_exhaustBlockUntil && (LONG)(now - g_exhaustBlockUntil) < 0) return 0.0f;
		float base = 100.0f;
		int cls = 1;
		if(g_cfg.classRegen)
		{
			cls = ArmorClass(PlayerArmor(), true);
			if(cls < 1) cls = 1;
			if(cls > 3) cls = 3;
			base = 100.0f * (1.0f - g_cfg.classRegenPenalty * (float)(cls - 1));
			if(base < 10.0f) base = 10.0f;
		}
		else if(g_cfg.armorRegenEnabled) { base = 100.0f / (1.0f + (PlayerArmor() / 100.0f) * g_cfg.armorRegenFactor); if(base < 10.0f) base = 10.0f; }
		else if(!g_cfg.regenEnabled) return -1.0f;
		// v0.29.13: a unica reducao da velocidade de recuperacao e a armadura. Sem fatores de poise, estamina baixa, pausa apos golpe nem bloqueio.
		if(g_cfg.regenEnabled && inCombat && g_cfg.classRegen && g_cfg.classRegenCombat[cls] > 0.0f) return g_cfg.classRegenCombat[cls];
		return base;
	}
	bool N_ModActive(StaticFunctionTag *) { ModSwitchTick(GetTickCount()); return ModOn(); }
	// v0.35.0: o clique do menu passa primeiro por aqui. A DLL escreve ela propria o interruptor (o global do save) e regista o pedido no log,
	// por isso o clique funciona mesmo que a propriedade do script do menu falhe, e o log mostra se o pedido chegou.
	bool N_RequestSwitch(StaticFunctionTag *, bool on)
	{
		if(!g_dataLoaded) { _MESSAGE("MCM REQUEST: switch -> %s ignored (game data not loaded yet)", on ? "ON" : "OFF"); return false; }
		WritePrivateProfileStringA("Interruptores", "Mod", on ? "1" : "0", g_iniPath);
		g_cfg.enabled = on ? 1 : 0;
		const bool wrote = true;
		_MESSAGE("MCM REQUEST: switch -> %s (ini written by the DLL)", on ? "ON" : "OFF");
		ModSwitchTick(GetTickCount());
		return wrote;
	}
	// v0.29.9: o plugin (esp/esm) esta na lista de carregados? (o MCM mostra se o VioLens foi detectado)
	bool N_ModLoaded(StaticFunctionTag *, BSFixedString name)
	{
		__try
		{
			if(!name.data) return false;
			DataHandler * dh = *((DataHandler **)0x012E2CB8);
			if(!dh) return false;
			const UInt32 n = dh->modList.loadedModCount;
			for(UInt32 i = 0; i < n && i < 0xFF; i++)
			{
				const ModInfo * mi = dh->modList.loadedMods[i];
				if(mi && _stricmp(mi->name, name.data) == 0) return true;
			}
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {}
		return false;
	}
	float N_GetExhaustMax(StaticFunctionTag *) { return g_cfg.exhaustMaxSeconds; }
	void N_ExhaustEnded(StaticFunctionTag *);
	float N_ExhaustSwingAgo(StaticFunctionTag *);
	// v0.29.9: a decisao de sair da exaustao passa para a DLL (uma unica chamada por ciclo em vez de ~8 chamadas ao jogo/ini no Papyrus).
	// Devolve 0 = continua exausto; 1 = terminou (a DLL ja deu a estamina de recuperacao e limpou o estado).
	SInt32 N_ExhaustTick(StaticFunctionTag *)
	{
		if(!g_playerExhausted) return 1;
		const DWORD now = GetTickCount();
		const float el = (float)(now - g_exhStartTick) / 1000.0f;
		const float swingAgo = N_ExhaustSwingAgo(NULL);
		const bool stopped = swingAgo >= g_cfg.exhStopSec;
		PlayerCharacter * pl = Engine::Player();
		bool done = false;
		if(el >= g_cfg.exhaustSeconds)
		{
			if(el >= g_cfg.exhaustMaxSeconds) done = true;
			else if(stopped && pl)
			{
				float c = 0.0f, m = 0.0f;
				if(ReadAV((Actor *)pl, 26, &c, &m) && m > 0.0f && c >= m * g_cfg.exhaustTargetPct / 100.0f) done = true;
			}
		}
		if(el >= g_cfg.exhaustMaxSeconds + 4.0f) done = true;
		if(!done) return 0;
		// so recebe o bonus quem parou de bater; quem insistiu ate ao limite fica so com a regeneracao normal
		if(stopped && pl)
		{
			float c = 0.0f, m = 0.0f;
			if(ReadAV((Actor *)pl, 26, &c, &m) && g_cfg.exhRecoverStam > c) RestoreAV((Actor *)pl, 26, g_cfg.exhRecoverStam - c);
		}
		N_ExhaustEnded(NULL);
		return 1;
	}
	float N_GetExhaustTarget(StaticFunctionTag *) { return g_cfg.exhaustTargetPct; }
	void N_ExhaustEnded(StaticFunctionTag *)
	{
		g_playerExhausted = 0;
		// o poise nao enche logo a seguir: reinicia o atraso de regeneracao
		Lock();
		{ StateMap::iterator it = g_states.find(0x14); if(it != g_states.end()) it->second.lastHit = GetTickCount(); }
		Unlock();
	}
	// segundos desde o ultimo golpe dado exausto (999 = nenhum recente)
	float N_ExhaustSwingAgo(StaticFunctionTag *)
	{
		if(!g_lastExhSwing) return 999.0f;
		return (float)(GetTickCount() - g_lastExhSwing) / 1000.0f;
	}

	float N_GetExhaustSeconds(StaticFunctionTag *)
	{
		return g_cfg.exhaustSeconds;
	}

	// O Papyrus viu a estamina do jogador a zero depois de pagar um golpe. true = pode entrar em exaustao agora.
	bool N_TryExhaust(StaticFunctionTag *)
	{
		if(!ModOn() || !g_cfg.exhaustEnabled) return false;
		PlayerCharacter * p = Engine::Player();
		if(!p) return false;
		ActorStats s;
		if(!ReadActorStats((Actor *)p, &s)) return false;
		const DWORD now = GetTickCount();
		bool ok = false;
		Lock();
		{
			PoiseState & st = FindOrCreate(s.id, ComputeMax(s), ComputeMaxPosture(s), now, !s.isPlayer && s.mass >= g_cfg.giantMass);
			const bool swingingNow = g_cfg.exhReenter && g_lastExhSwing && (LONG)(now - g_lastExhSwing) < 3000;
			if((now >= st.exhaustReadyAt || swingingNow) && now >= st.bleedUntil)
			{
				st.exhaustReadyAt = now + (DWORD)(g_cfg.exhaustCooldown * 1000.0f);
				st.exhaustUntil = now + (DWORD)(g_cfg.exhaustSeconds * 1000.0f);
				ok = true;
			}
		}
		Unlock();
		if(ok) { g_exhaustBlockUntil = GetTickCount() + (DWORD)(g_cfg.exhaustSeconds * 1000.0f); g_exhStartTick = GetTickCount(); g_playerExhausted = 1; _MESSAGE("EXHAUSTION: player ran out of stamina by swinging"); }
		return ok;
	}

	// Exhausted player swings: each swing costs poise (light/heavy percent of max); at 0 the player stumbles back.
	void N_SelfPoise(StaticFunctionTag *, bool heavy)
	{
		if(!ModOn() || !g_playerExhausted) return;
		g_lastExhSwing = GetTickCount();
		const float pct = heavy ? g_cfg.selfPoiseHeavy : g_cfg.selfPoiseLight;
		if(!(pct > 0.0f)) return;
		const DWORD now = GetTickCount();
		bool broke = false;
		Lock();
		StateMap::iterator it = g_states.find(0x14);
		if(it != g_states.end())
		{
			PoiseState & st = it->second;
			if(now >= st.lockUntil && now >= st.protUntil && st.cur > 0.0f)
			{
				st.cur -= st.max * pct / 100.0f;
				st.lastHit = now;
				if(st.cur <= 0.0f) { st.cur = 0.0f; st.lockUntil = now + (DWORD)(g_cfg.lockSecondsPlayer * 1000.0f); g_selfLockUntil = st.lockUntil; broke = true; }
			}
		}
		Unlock();
		if(broke)
		{
			TESForm * f = LookupFormByID(0x14);
			if(f) { _MESSAGE("SELF POISE BREAK: exhausted player ran out of poise by swinging"); if(g_cfg.behavior) NativeStaggerTier((TESObjectREFR *)f, 3, NULL); else NativeStagger((TESObjectREFR *)f); }
		}
	}

	void N_PowerStart(StaticFunctionTag *)
	{
		g_powerUntil = GetTickCount() + 1500;
	}

	// Usado pelo MCM: le e escreve o .ini (a DLL recarrega logo a seguir).
	float N_IniGetF(StaticFunctionTag *, BSFixedString section, BSFixedString key, float def)
	{
		if(!section.data || !key.data) return def;
		float v = def;
		if(IniCacheGet(section.data, key.data, &v)) return v;
		return def;
	}

	void N_IniSetF(StaticFunctionTag *, BSFixedString section, BSFixedString key, float value)
	{
		if(!section.data || !key.data) return;
		char buf[48];
		_snprintf_s(buf, sizeof(buf), _TRUNCATE, "%.3f", value);
		// v0.26.2: so grava se o valor mudou, e NAO recarrega a cada chave: a DLL repara na alteracao do ficheiro (MaybeReloadConfig, a cada 2 s) e recarrega UMA vez.
		const float nv = (float)atof(buf);
		float cur = 0.0f;
		if(IniCacheGet(section.data, key.data, &cur) && fabsf(cur - nv) < 0.0005f) return;
		WritePrivateProfileStringA(section.data, key.data, buf, IniFileFor(section.data));
		IniCachePut(section.data, key.data, nv);
	}

	// O Papyrus escreve no log do plugin (para descobrirmos o que se passa no jogo).
	void N_Log(StaticFunctionTag *, BSFixedString msg)
	{
		if(g_cfg.diag && msg.data) _MESSAGE("papyrus: %s", msg.data);
	}

	SInt32 N_GetLanguage(StaticFunctionTag *)
	{
		return g_cfg.language;
	}

	// Depois do ResetHealthAndLimbs (vida cheia): baixa a vida para HealthPercent.
	void N_LifeRecover(StaticFunctionTag *)
	{
		Actor * pl = (Actor *)Engine::Player();
		float cur = 0.0f, mx = 0.0f;
		if(pl && ReadAV(pl, 24, &cur, &mx))
		{
			float target = mx * g_cfg.livesHealthPct / 100.0f;
			if(target < 1.0f) target = 1.0f;
			InterlockedExchange(&g_ownRestoreBusy, 1);
			if(target != cur) RestoreAV(pl, 24, target - cur);
			InterlockedExchange(&g_ownRestoreBusy, 0);
		}
		g_invulnUntil = GetTickCount() + (DWORD)(g_cfg.livesInvuln * 1000.0f);
		SyncEssential();
		_MESSAGE("papyrus: extra life recovery - health set to %.0f%%, invulnerable %.1f s, essential=%d", g_cfg.livesHealthPct, g_cfg.livesInvuln, LivesAvailable(pl) > 0 ? 1 : 0);
	}
	SInt32 N_LifeMethod(StaticFunctionTag *)
	{
		return g_cfg.livesEssential ? 1 : 0;
	}
	void N_SyncEssential(StaticFunctionTag *)
	{
		SyncEssential();
	}
	void N_BossRecover(StaticFunctionTag *, Actor * b)
	{
		if(!b) return;
		float cur = 0.0f, mx = 0.0f;
		if(ReadAV(b, 24, &cur, &mx))
		{
			float target = mx * g_cfg.bossHealthPct / 100.0f;
			if(target < 1.0f) target = 1.0f;
			if(target > cur) RestoreAV(b, 24, target - cur);
		}
		_MESSAGE("papyrus: boss %08X health restored to %.0f%%", (UInt32)b->formID, g_cfg.bossHealthPct);
	}
	SInt32 N_RecentAttacker(StaticFunctionTag *, SInt32 idx)
	{
		if(idx < 0 || idx > 3) return 0;
		if(GetTickCount() - g_recentAtk[idx].tick > 20000) return 0;
		return (SInt32)g_recentAtk[idx].id;
	}
	void N_OwnAnim(StaticFunctionTag *, SInt32 ms)
	{
		g_ownAnimUntil = GetTickCount() + (DWORD)(ms > 0 ? ms : 0);
	}
	bool N_BleedAccepted(StaticFunctionTag *, SInt32 id)
	{
		bool r = false;
		const DWORD now = GetTickCount();
		for(int i = 0; i < g_bleedAccN; i++) if((SInt32)g_bleedAcc[i].id == id && g_bleedAcc[i].ok && now - g_bleedAcc[i].tick < 2500) r = true;
		return r;
	}
	void N_BleedDone(StaticFunctionTag *, SInt32 packed)
	{
		if(g_cfg.diag) _MESSAGE("papyrus: bleedout #%d finished (the victim should be standing again)", (int)((packed >> 3) & 0x1FFFFF));
	}

	bool RegisterPapyrus(VMClassRegistry * registry)
	{
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, float>("GetBleedSeconds", "NahIDWinNative", N_GetBleedSeconds, registry));
		registry->RegisterFunction(new NativeFunction3 <StaticFunctionTag, float, SInt32, SInt32, float>("GetSwingCost", "NahIDWinNative", N_GetSwingCost, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, bool>("ModActive", "NahIDWinNative", N_ModActive, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, bool, bool>("RequestSwitch", "NahIDWinNative", N_RequestSwitch, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, SInt32>("ExhaustTick", "NahIDWinNative", N_ExhaustTick, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, bool, BSFixedString>("ModLoaded", "NahIDWinNative", N_ModLoaded, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, SInt32>("SwingEvent", "NahIDWinNative", N_SwingEvent, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, float>("GetRegenPercent", "NahIDWinNative", N_GetRegenPercent, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, float, bool>("GetCombatRegen", "NahIDWinNative", N_GetCombatRegen, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, float, SInt32>("StaggerMag", "NahIDWinNative", N_StaggerMag, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, float, SInt32>("StaggerDir", "NahIDWinNative", N_StaggerDir, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, SInt32>("ExecAttacker", "NahIDWinNative", N_ExecAttacker, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, float>("GetExhaustSeconds", "NahIDWinNative", N_GetExhaustSeconds, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, float>("GetExhaustMax", "NahIDWinNative", N_GetExhaustMax, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, float>("GetExhaustTarget", "NahIDWinNative", N_GetExhaustTarget, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, void>("ExhaustEnded", "NahIDWinNative", N_ExhaustEnded, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, float>("ExhaustSwingAgo", "NahIDWinNative", N_ExhaustSwingAgo, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, bool>("TryExhaust", "NahIDWinNative", N_TryExhaust, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, void>("PowerStart", "NahIDWinNative", N_PowerStart, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, float>("SetWornWeight", "NahIDWinNative", N_SetWornWeight, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, float>("SetWornScore", "NahIDWinNative", N_SetWornScore, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, SInt32>("SetLeftType", "NahIDWinNative", N_SetLeftType, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, BSFixedString>("Log", "NahIDWinNative", N_Log, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, SInt32>("GetLanguage", "NahIDWinNative", N_GetLanguage, registry));
		registry->RegisterFunction(new NativeFunction3 <StaticFunctionTag, float, BSFixedString, BSFixedString, float>("IniGetF", "NahIDWinNative", N_IniGetF, registry));
		registry->RegisterFunction(new NativeFunction3 <StaticFunctionTag, void, BSFixedString, BSFixedString, float>("IniSetF", "NahIDWinNative", N_IniSetF, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, SInt32>("BleedDone", "NahIDWinNative", N_BleedDone, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, void>("ScriptReady", "NahIDWinNative", N_ScriptReady, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, SInt32>("SetLivesUsed", "NahIDWinNative", N_SetLivesUsed, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, void>("LifeRecover", "NahIDWinNative", N_LifeRecover, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, SInt32>("LifeMethod", "NahIDWinNative", N_LifeMethod, registry));
		registry->RegisterFunction(new NativeFunction0 <StaticFunctionTag, void>("SyncEssential", "NahIDWinNative", N_SyncEssential, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, Actor *>("BossRecover", "NahIDWinNative", N_BossRecover, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, SInt32, SInt32>("RecentAttacker", "NahIDWinNative", N_RecentAttacker, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, SInt32>("OwnAnim", "NahIDWinNative", N_OwnAnim, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, bool>("SelfPoise", "NahIDWinNative", N_SelfPoise, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, bool, SInt32>("BleedAccepted", "NahIDWinNative", N_BleedAccepted, registry));
		registry->RegisterFunction(new NativeFunction1 <StaticFunctionTag, void, SInt32>("Ack", "NahIDWinNative", N_Ack, registry));
		_MESSAGE("papyrus functions registered (NahIDWinNative)");
		return true;
	}

	// Ator de um handle (so usado de imediato, na mesma chamada do SWF). Sem objetos com destrutor.
	Actor * ActorFromHandle(UInt32 h)
	{
		__try
		{
			if(h == 0 || h == 0x00100000 || h == 0xFFFFFFFF) return NULL;
			TESObjectREFR * ref = NULL;
			if(!LookupREFRByHandle(&h, &ref) || !ref) return NULL;
			Actor * res = NULL;
			if(ref->formType == kFormType_Character) res = (Actor *)ref;
			ref->handleRefObject.DecRefHandle();	// a procura incrementa a contagem
			return res;
		}
		__except(EXCEPTION_EXECUTE_HANDLER)
		{
			return NULL;
		}
	}

	// Lock-on do mod Soft Target LE (se estiver instalado e com as funcoes exportadas).
	UInt32 SoftTargetId()
	{
		static bool searched = false;
		typedef UInt32 (__cdecl * GetFn)();
		static GetFn lockFn = NULL, assistFn = NULL;
		if(!searched)
		{
			searched = true;
			HMODULE m = GetModuleHandleA("SoftTargetLE.dll");
			if(m)
			{
				lockFn = (GetFn)GetProcAddress(m, "SoftTarget_GetLockedFormID");
				assistFn = (GetFn)GetProcAddress(m, "SoftTarget_GetAssistFormID");
			}
			_MESSAGE("hud target: Soft Target LE %s", (lockFn || assistFn) ? "found (lock-on read directly)" : "not found/without exports");
		}
		__try
		{
			UInt32 id = lockFn ? lockFn() : 0;
			if(!id && assistFn) id = assistFn();
			return id;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
	}

	Actor * ActorFromFormId(UInt32 id)
	{
		__try
		{
			if(!id) return NULL;
			TESForm * f = LookupFormByID(id);
			if(f && f->formType == kFormType_Character) return (Actor *)f;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { }
		return NULL;
	}

	// Inimigos que o jogo considera hostis ao jogador neste momento (lista do proprio jogador).
	int CollectEngineHostiles(UInt32 * ids, int n, int cap)
	{
		__try
		{
			PlayerCharacter * pc = Engine::Player();
			if(!pc) return n;
			for(UInt32 i = 0; i < pc->hostileHandles.count && n < cap; i++)
			{
				Actor * a = ActorFromHandle(pc->hostileHandles[i]);
				if(a) ids[n++] = a->formID;
			}
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { }
		return n;
	}

	// v0.29.12: estamina sem Papyrus a cada ciclo: a DLL decide a regeneracao e o fim da exaustao; so envia um evento quando o valor muda.
	void TickRegen(DWORD now)
	{
		static DWORD lastT = 0;
		if(lastT && now - lastT < 250) return;
		lastT = now;
		static bool wasOn = true, first = true;
		const bool on = ModOn();
		if(first || on != wasOn) { first = false; wasOn = on; ApplyStaminaGMST(); g_regenResend = 1; }
		if(!on || !g_cfg.stamEnabled || !g_dataLoaded) return;
		PlayerCharacter * pl = Engine::Player();
		if(!pl) return;
		if(g_playerExhausted) N_ExhaustTick(NULL);
		bool inCombat = false;
		__try { inCombat = ((Actor *)pl)->IsInCombat(); } __except(EXCEPTION_EXECUTE_HANDLER) { inCombat = false; }
		const float r = N_GetCombatRegen(NULL, inCombat);
		if(r < 0.0f) return;
		static float lastSent = -999.0f;
		static bool lastEx = false;
		const bool ex = g_playerExhausted != 0;
		if(g_regenResend) { lastSent = -999.0f; g_regenResend = 0; }
		if(fabsf(r - lastSent) < 1.0f && ex == lastEx) return;
		lastSent = r; lastEx = ex;
		SendRegenEvent(r, ex);
	}

	// v0.36.0: o ciclo do mod corre no PlayerCharacter::Update (todas as frames), nao no HUD.
	// Antes, TickRegen/fim da exaustao/bloqueio/etc. so corriam se o widget do HUD carregasse: sem barras o mod ficava parado.
	void PlayerFrame(DWORD now)
	{
		ModSwitchTick(now);
		const bool ready = ModOn() && g_dataLoaded && Engine::Player() && !AnyMenuOpen() && (LONG)(now - g_settleUntil) >= 0;
		if(!ready) return;
		MaybeReloadConfig(now);	// v0.26.2: o MCM grava o .ini sem recarregar; aqui a DLL repara e recarrega uma vez
		static DWORD lastTicks = 0;
		if(g_cfg.tickMs <= 0 || now - lastTicks >= (DWORD)g_cfg.tickMs)
		{
			lastTicks = now;
			LARGE_INTEGER pq0 = {}, pq1 = {}, pqf = {};
			if(g_cfg.diag) QueryPerformanceCounter(&pq0);
			TickRegen(now);
			TickLockJobs(now);
			TickBlockResend(now);
			TickNpcSwings(now);
			TickNpcSwingEvents(now);
			TickRegenHold(now);
			TickRecover(now);
			TickParryCap(now);
			TickBlockReact(now);
			TickPerilous(now);
			ModStateTick();
			TickFleeWatch(now);
			if(g_cfg.diag)
			{
				// v0.29.18: custo do ciclo do mod, uma linha por minuto (no maximo 12)
				QueryPerformanceCounter(&pq1); QueryPerformanceFrequency(&pqf);
				static double pSum = 0.0, pMax = 0.0; static unsigned pN = 0; static DWORD pT0 = 0; static int pLogged = 0;
				const double pms = pqf.QuadPart ? (double)(pq1.QuadPart - pq0.QuadPart) * 1000.0 / (double)pqf.QuadPart : 0.0;
				pSum += pms; if(pms > pMax) pMax = pms; pN++;
				if(!pT0) pT0 = now;
				if(now - pT0 >= 60000 && pN)
				{
					if(pLogged++ < 12)
					{
						Lock(); const unsigned ns = (unsigned)g_states.size(), nj = (unsigned)g_lockJobs.size(); Unlock();
						_MESSAGE("PERF: mod cycle avg %.2f ms, max %.2f ms over %u cycles; states=%u lockJobs=%u", pSum / (double)pN, pMax, pN, ns, nj);
					}
					pSum = 0.0; pMax = 0.0; pN = 0; pT0 = now;
				}
			}
		}
		if(g_execTick && now - g_execTick < 15000)
		{
			// vigia da vida do jogador depois de uma execucao (para descobrir o que o mata)
			static DWORD lastW = 0; static float lastHp = -1.0f;
			if(now - lastW >= 200)
			{
				lastW = now;
				float c = 0.0f, m = 0.0f;
				if(ReadAV((Actor *)Engine::Player(), 24, &c, &m) && (lastHp < 0.0f || c < lastHp - 2.0f || c <= 0.5f))
					_MESSAGE("EXEC-WATCH: %d ms after execution: player hp %.1f/%.1f (before %.1f) essential=%d lives=%d", (int)(now - g_execTick), c, m, lastHp, (int)PlayerEssentialFlag(), (int)LivesAvailable((Actor *)Engine::Player()));
				if(c > 0.0f || lastHp < 0.0f) lastHp = c;
			}
		}
		SyncEssential();
	}

	typedef void (__thiscall * PlayerUpdateFn)(PlayerCharacter *, float);
	PlayerUpdateFn	g_origPlayerUpdate = NULL;
	volatile LONG	g_frameBusy = 0;
	volatile DWORD	g_frameLast = 0;
	volatile LONG	g_frameHooked = 0;

	void __fastcall HookPlayerUpdate(PlayerCharacter * self, void *, float dt)
	{
		g_origPlayerUpdate(self, dt);
		const DWORD now = GetTickCount();
		const DWORD interval = (g_cfg.tickMs >= 16 && g_cfg.tickMs <= 250) ? (DWORD)g_cfg.tickMs : 30u;
		if(now - g_frameLast < interval) return;	// respeita [Performance] Mode
		if(InterlockedExchange(&g_frameBusy, 1) != 0) return;
		g_frameLast = now;
		PlayerFrame(now);
		InterlockedExchange(&g_frameBusy, 0);
	}

	// v0.38.0: a exaustao tem as suas penalidades mas nao prende o controlo; insistir em bater exausto causa o self poise break e ENTAO o ataque fica preso.
	// O botao de ataque (mao direita, normal e forte) e travado no handler de entrada do jogo
	// (AttackBlockHandler::ProcessButton, slot 4 da vtable 0x010D451C, funcao 0x00774CB0 verificada no TESV.exe 1.9.32), antes de haver animacao ou custo.
	// O bloqueio (botao esquerdo) e a soltura do botao passam sempre; com a guarda levantada o ataque passa (bash).
	typedef void (__thiscall * AttackBlockPBFn)(void *, ButtonEvent *, void *);
	AttackBlockPBFn	g_origAttackBlockPB = NULL;
	volatile LONG	g_atkInputHooked = 0;

	bool AttackInputGated(ButtonEvent * be)
	{
		if(KhaosHost::IsMenuOpen()) return true;
		if(!be || !g_cfg.exhaustBlockInput || !g_selfLockUntil || (LONG)(GetTickCount() - g_selfLockUntil) >= 0 || !ModOn()) return false;
		__try
		{
			if(be->eventType != InputEvent::kEventType_Button) return false;
			const BSFixedString * control = be->GetControlID();
			if(!control || !control->data || strcmp(control->data, "Right Attack/Block") != 0) return false;
			float value = 0.0f;
			memcpy(&value, &be->flags, sizeof(value));
			if(value == 0.0f) return false;	// soltar o botao passa sempre
			if(g_blockHeld) return false;	// guarda levantada: bash
			return true;
		}
		__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
	}

	void __fastcall HookAttackBlockPB(void * self, void *, ButtonEvent * be, void * data)
	{
		if(AttackInputGated(be)) return;
		g_origAttackBlockPB(self, be, data);
	}

	void InstallAttackInputHook()
	{
		if(g_atkInputHooked) return;
		void ** slot = (void **)(0x010D451C + 4 * 4);
		static const unsigned char expect[14] = { 0x83,0xEC,0x20,0x53,0x56,0x8B,0xF1,0x33,0xDB,0x38,0x5E,0x24,0x74,0x47 };
		unsigned char have[14];
		if(!ReadBytes((void *)0x00774CB0, have, 14) || memcmp(have, expect, 14) != 0)
		{
			_MESSAGE("attack input hook: the game function at 00774CB0 does not match - NOT installed (the exhausted player can keep attacking)");
			return;
		}
		DWORD protection = 0, ignored = 0;
		if(!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &protection)) { _MESSAGE("attack input hook: could not unprotect the slot - NOT installed"); return; }
		void * previous = NULL;
		bool ok = false;
		for(int tries = 0; tries < 8; tries++)
		{
			previous = *slot;
			if(!IsExecutableAddr(previous)) break;
			g_origAttackBlockPB = (AttackBlockPBFn)previous;
			if(InterlockedCompareExchangePointer(slot, (void *)&HookAttackBlockPB, previous) == previous) { ok = true; break; }
		}
		VirtualProtect(slot, sizeof(void *), protection, &ignored);
		if(ok) { g_atkInputHooked = 1; _MESSAGE("attack input hook: slot %08X chained to %p (exhausted player: the right attack button is held back)", (unsigned)(UInt32)slot, previous); }
		else { g_origAttackBlockPB = NULL; _MESSAGE("attack input hook: could not install"); }
	}

	// Slot 172 da vtable do PlayerCharacter (0x010D201C) = Update(float). Verificado no TESV.exe 1.9.32: a funcao original e a 0x0074EF80.
	void InstallFrameHook()
	{
		if(g_frameHooked) return;
		void ** slot = (void **)(0x010D201C + 172 * 4);
		static const unsigned char expect[12] = { 0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x81,0xEC,0x84,0x00,0x00,0x00 };
		unsigned char have[12];
		if(!ReadBytes((void *)0x0074EF80, have, 12) || memcmp(have, expect, 12) != 0)
		{
			_MESSAGE("frame hook: the game function at 0074EF80 does not match - NOT installed (the mod cycle will NOT run)");
			return;
		}
		DWORD protection = 0, ignored = 0;
		if(!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &protection)) { _MESSAGE("frame hook: could not unprotect the slot - NOT installed (the mod cycle will NOT run)"); return; }
		void * previous = NULL;
		bool ok = false;
		for(int tries = 0; tries < 8; tries++)
		{
			previous = *slot;
			if(!IsExecutableAddr(previous)) break;
			g_origPlayerUpdate = (PlayerUpdateFn)previous;
			if(InterlockedCompareExchangePointer(slot, (void *)&HookPlayerUpdate, previous) == previous) { ok = true; break; }
		}
		VirtualProtect(slot, sizeof(void *), protection, &ignored);
		if(ok) { g_frameHooked = 1; _MESSAGE("frame hook: player update slot %08X chained to %p (the mod cycle runs here, independent of the HUD)", (unsigned)(UInt32)slot, previous); }
		else { g_origPlayerUpdate = NULL; _MESSAGE("frame hook: could not install - the mod cycle will NOT run"); }
	}
	// ------------------------------------------------------------------ mensagens do SKSE
	void OnMessage(SKSEMessagingInterface::Message * message)
	{
		if(!message) return;
		switch(message->type)
		{
			case SKSEMessagingInterface::kMessage_PostPostLoad:
				TryHud();
				break;

			case SKSEMessagingInterface::kMessage_DataLoaded:
				g_hitEventDispatcher->AddEventSink(&g_hitSink);
				_MESSAGE("hit event receiver registered");
				if(g_inputEventDispatcher && *g_inputEventDispatcher)
				{
					(*g_inputEventDispatcher)->AddEventSink(&g_inputSink);
					_MESSAGE("input receiver registered (parry on the block button, execute key)");
				}
				else _MESSAGE("WARNING: the input dispatcher is not available - no parry and no execute key");
				g_dataLoaded = true;
				BuildWeaponTable();
				InstallHealthHook();
				InstallHitHook();
				InstallProjectileHook();
				InstallFrameHook();
				InstallAttackInputHook();
				TryHud();	// v0.30.0: os Game Settings so se aplicam depois de carregar um save (e so com o mod ligado)
				break;

			case SKSEMessagingInterface::kMessage_NewGame:
			case SKSEMessagingInterface::kMessage_PostLoadGame:
				ParryCore::ClearAll();
				ClearStates(message->type == SKSEMessagingInterface::kMessage_NewGame ? "new game" : "load game");
				g_settleUntil = GetTickCount() + 3000;	// v0.30.0: durante 3 s depois de carregar o mod nao faz nada
				InterlockedExchange(&g_modLast, -1);		// e o estado ligado/desligado do save novo volta a ser avaliado
				if(Engine::Player()) EnsureNotifyHook((TESObjectREFR *)Engine::Player());
				DumpVtable();	// v0.30.0: os Game Settings so se aplicam quando o save assentou (ModSwitchTick), nao aqui
				SendLoadEvent();
				break;

			default:
				break;
		}
	}
}

extern "C"
{

bool SKSEPlugin_Query(const SKSEInterface * skse, PluginInfo * info)
{
	gLog.OpenRelative(CSIDL_MYDOCUMENTS, PLUGIN_LOG_FILE);
	_MESSAGE("NahIDWin " PLUGIN_VERSION_STR " (built " __DATE__ " " __TIME__ ")");

	info->infoVersion	= PluginInfo::kInfoVersion;
	info->name			= PLUGIN_NAME;
	info->version		= 1;

	g_pluginHandle = skse->GetPluginHandle();

	if(skse->isEditor) { _MESSAGE("ABORTING: loaded in the editor"); return false; }

	_MESSAGE("game runtime %08X (1.9.32.0 is %08X)", skse->runtimeVersion, RUNTIME_VERSION_1_9_32_0);
	if(skse->runtimeVersion != RUNTIME_VERSION_1_9_32_0)
	{
		_MESSAGE("ABORTING: unsupported runtime");
		return false;
	}
	return true;
}

static void KhaosOnConfigChanged() { LoadConfig(); }
static void KhaosOnRecoverGame()
{
	Lock();
	g_states.clear();
	g_exhaustBlockUntil = 0;
	g_deflectOn = 0;
	g_blockHeld = 0;
	Unlock();
	ParryCore::ClearAll();
	_MESSAGE("KHA-OS: jogo recuperado / estados limpos");
}
static void KhaosOnApplyProfile(int profile)
{
	if(profile == 0) // Easy
	{
		KhaosHost::WriteIniF("Posture", "Difficulty", 0.70f);
		KhaosHost::WriteIniI("Difficulty", "PlayerDamagePercent", 75);
		KhaosHost::WriteIniI("Difficulty", "NpcDamagePercent", 125);
		KhaosHost::WriteIniF("GuardBreak", "DamageMult", 1.0f);
	}
	else if(profile == 2) // Hard
	{
		KhaosHost::WriteIniF("Posture", "Difficulty", 1.35f);
		KhaosHost::WriteIniI("Difficulty", "PlayerDamagePercent", 130);
		KhaosHost::WriteIniI("Difficulty", "NpcDamagePercent", 85);
		KhaosHost::WriteIniF("GuardBreak", "DamageMult", 1.35f);
	}
	else // Normal
	{
		KhaosHost::WriteIniF("Posture", "Difficulty", 1.0f);
		KhaosHost::WriteIniI("Difficulty", "PlayerDamagePercent", 100);
		KhaosHost::WriteIniI("Difficulty", "NpcDamagePercent", 100);
		KhaosHost::WriteIniF("GuardBreak", "DamageMult", 1.1f);
	}
	LoadConfig();
}
static void KhaosOnResetDefaults()
{
	KhaosHost::WriteIniI("Interruptores", "Mod", 1);
	KhaosHost::WriteIniI("Interruptores", "Parry", 1);
	KhaosHost::WriteIniI("Interruptores", "Deflect", 1);
	KhaosHost::WriteIniI("Magic", "DeflectRecast", 1);
	KhaosHost::WriteIniI("Parry", "WindowMs", 1000);
	KhaosHost::WriteIniI("Parry", "AttackerStagger", 1);
	KhaosHost::WriteIniI("Parry", "BlockReactEvents", 1);
	KhaosHost::WriteIniI("Difficulty", "Profile", 1);
	KhaosHost::WriteIniI("Difficulty", "ManageDamage", 0);
	KhaosOnApplyProfile(1);
}

bool SKSEPlugin_Load(const SKSEInterface * skse)
{
	g_mainTid = GetCurrentThreadId();
	ResolveIniPath();
	KhaosHost::SetIniPath(g_iniPath);
	KhaosHost::SetCallbacks(&KhaosOnConfigChanged, &KhaosOnRecoverGame, &KhaosOnApplyProfile, &KhaosOnResetDefaults, [](const char * m) { _MESSAGE("%s", m); });
	LoadConfig();
	g_messaging = (SKSEMessagingInterface *)skse->QueryInterface(kInterface_Messaging);
	if(!g_messaging || !g_messaging->RegisterListener(g_pluginHandle, "SKSE", OnMessage))
	{
		_MESSAGE("ABORTING: the messaging interface is not available");
		return false;
	}

	g_papyrus = (SKSEPapyrusInterface *)skse->QueryInterface(kInterface_Papyrus);
	if(g_papyrus && g_papyrus->Register(RegisterPapyrus))
		_MESSAGE("papyrus interface: registration queued");
	else
		_MESSAGE("papyrus interface not available - stagger mode 0 will not be confirmed by the script");

	_MESSAGE("running");
	return true;
}

// ---- KHA-OS API v2 exports (Fase 1)
bool KHAOS_Query(KHAOS_PluginInfo * out)
{
	const bool ok = KhaosHost::Query(out);
	static volatile LONG s_qLogged = 0;
	if(InterlockedCompareExchange(&s_qLogged, 1, 0) == 0)
		_MESSAGE("KHA-OS: Query called (ok=%d api=%u struct=%u)", (int)ok, out ? out->apiVersion : 0u, out ? out->structSize : 0u);
	return ok;
}
void KHAOS_SetHosted(bool hosted)
{
	KhaosHost::SetHosted(hosted);
	_MESSAGE("KHA-OS: SetHosted(%d)", (int)hosted);
}
void KHAOS_ToggleMenu()
{
	KhaosHost::ToggleMenu();
	_MESSAGE("KHA-OS: ToggleMenu -> open=%d", (int)KhaosHost::IsMenuOpen());
}
bool KHAOS_IsMenuOpen() { return KhaosHost::IsMenuOpen(); }
void KHAOS_RenderFrame(void * hwnd, void * device, int width, int height)
{
	static volatile LONG s_logged = 0;
	if(KhaosHost::IsMenuOpen() && InterlockedCompareExchange(&s_logged, 1, 0) == 0)
		_MESSAGE("KHA-OS: first RenderFrame (hwnd=%p dev=%p %dx%d)", hwnd, device, width, height);
	KhaosHost::RenderFrame(hwnd, device, width, height);
}
bool KHAOS_ProcessWndProc(void * hwnd, unsigned int msg, uintptr_t wParam, intptr_t lParam) { return KhaosHost::ProcessWndProc(hwnd, msg, wParam, lParam); }

};
