#include <iostream>
#include "dllmain.h"
#include "Patches.h"
#include "Game.h"
#include "Settings.h"
#include <atomic>
#include <string>
#include <vector>
#include "Utils.h"
#include "GameFlags.h"
#include "imgui.h"

void SetEmListParamExtensions(cEm* em, EM_LIST* emData)
{
	// Game sometimes uses hardcoded stack-based EM_LIST to spawn certain enemies
	// In those cases, 0xA & 0x1C usually are left untouched, resulting in random stack data being used
	// To protect against that, we'll only allow param extensions from emData that came from pG->emList_5410
	GLOBAL_WK* pG = GlobalPtr();
	if (emData < pG->Em_list_5410 || emData >= &pG->Em_list_5410[256])
		return;

	if ((emData->be_flag_0 & EM_BE_FLAG_MODEXP_SPEEDSCALE) != EM_BE_FLAG_MODEXP_SPEEDSCALE)
		return;

	if (!emData->percentageMotionSpeed_1C && !emData->percentageScale_1E)
		return;

	// let it run the cEm's EmXX_R0_init function before we apply changes
	// (since that has a good chance of overwriting scale value)
	if (em->r_no_0_FC == uint8_t(cEm::Routine0::Init))
		em->move();

	if (emData->percentageMotionSpeed_1C)
		em->Motion_1D8.Seq_speed_C0 = float(double(emData->percentageMotionSpeed_1C) / 100.0f);

	if (emData->percentageScale_1E)
	{
		auto scalePercent = float(double(emData->percentageScale_1E) / 100.0f);
		em->scale_AC.x *= scalePercent;
		em->scale_AC.y *= scalePercent;
		em->scale_AC.z *= scalePercent;

		if (IsGanado(em->id_100))
		{
			// cEm10 holds a seperate scale value that it seems to grow/shrink the actual scale towards each frame
			// make sure we update that as well
			cEm10* em10 = (cEm10*)em;
			em10->Scale_498 = em->scale_AC;
		}
	}
}

cEm* (__cdecl* EmSetEvent)(EM_LIST* emData);
cEm* __cdecl EmSetEvent_Hook(EM_LIST* emData)
{
	cEm* result = EmSetEvent(emData);
	// TODO: check if result == errEm

	SetEmListParamExtensions(result, emData);
	return result;
}

cEm* (__cdecl* EmSetFromList2)(unsigned int em_list_no, int a2);
cEm* __cdecl EmSetFromList2_Hook(unsigned int em_list_no, int a2)
{
	cEm* result = EmSetFromList2(em_list_no, a2);
	SetEmListParamExtensions(result, &GlobalPtr()->Em_list_5410[em_list_no]);

	return result;
}

void __fastcall EmSetFromList_Hook(cEm* em, uint32_t unused)
{
	SetEmListParamExtensions(em, &GlobalPtr()->Em_list_5410[em->emListIndex_3A0]);
	em->move(); // code we patched to jump here
}

void __declspec(naked) EmSetFromList_Hook_Trampoline()
{
	__asm
	{
		mov ecx, eax
		jmp EmSetFromList_Hook
	}
}

BOOL (__fastcall* cEtcTbl__RegistData)(void* thisptr, void* unused, ETS_DATA* pEts, cEm* pPtr);
BOOL __fastcall cEtcTbl__RegistData_Hook(void* thisptr, void* unused, ETS_DATA* pEts, cEm* pPtr)
{
	BOOL ret = cEtcTbl__RegistData(thisptr, unused, pEts, pPtr);

	// update cEm scale value from the ETS data
	// (why doesn't game do this already? ETS data already has a field specifically for scale...)
	if (ret && pPtr)
	{
		Vec scale_model = pEts->scale_4;
		Vec scale_collision = scale_model;

		// Unfortunately some vanilla ETS entries have bad scale values set for some reason, even though game doesn't actually use them
		// Those values usually don't make sense, if our code applies them to the model then it usually won't have a good result
		// So we'll check for flag 0x40 at offset 0x3 into the entry first before applying it
		if ((pEts->expansion_Flag_3 & 0x40) == 0x40 || re4t::cfg->bForceETSApplyScale)
		{
			// Check if "short mode" flag is set
			// If it is, the 12 bytes for scale are treated as two 6-byte "short vectors"
			// First vector controls the scale of model, second one controls collision scale
			// Both "short vector" values are treated as percentages, eg. setting to 200 will scale by 2x
			// If the flag isn't set then both model & collision are scaled by the normal 12-byte scale vector
			// (short mode requires both flag 0x40 and 0x80 to be set at offset 0x3, so 0x3 should be set to 0xC0)
			if ((pEts->expansion_Flag_3 & 0x80) == 0x80)
			{
				scale_model.x = float(double(pEts->expansion_PercentScaleModel_4.x) / 100.0f);
				scale_model.y = float(double(pEts->expansion_PercentScaleModel_4.y) / 100.0f);
				scale_model.z = float(double(pEts->expansion_PercentScaleModel_4.z) / 100.0f);
				scale_collision.x = float(double(pEts->expansion_PercentScaleCollision_A.x) / 100.0f);
				scale_collision.y = float(double(pEts->expansion_PercentScaleCollision_A.y) / 100.0f);
				scale_collision.z = float(double(pEts->expansion_PercentScaleCollision_A.z) / 100.0f);
			}

			// Only apply the scales if they aren't all 0, or the expansion flag is set (showing that the values are intended)
			// (otherwise ForceETSApplyScale could end up applying scale of 0 to things, since some ETS entry scales are 0 already)
			if ((scale_model.x != 0 || scale_model.y != 0 || scale_model.z != 0) || (pEts->expansion_Flag_3 & 0x40) == 0x40)
				pPtr->scale_AC = scale_model;

			if ((scale_collision.x != 0 || scale_collision.y != 0 || scale_collision.z != 0) || (pEts->expansion_Flag_3 & 0x40) == 0x40)
			{
				pPtr->atari_2B4.m_height_14 *= scale_collision.z;

				// Update "rs" values - radius [for] square?
				pPtr->atari_2B4.m_radius_C *= scale_collision.x;
				pPtr->atari_2B4.m_radius_n_1C *= scale_collision.x;

				// Update "ro" values
				pPtr->atari_2B4.m_radius2_10 *= scale_collision.x;
				pPtr->atari_2B4.m_radius2_n_20 *= scale_collision.x;

				// Update "ra" values
				pPtr->atari_2B4.m_radius3_2C *= scale_collision.x;

				// Some models collision seems to use an offset for some reason
				// Multiplying against our scale mostly seems to fix it though
				pPtr->atari_2B4.m_offset_0.x *= scale_collision.x;
				pPtr->atari_2B4.m_offset_0.y *= scale_collision.y;
				pPtr->atari_2B4.m_offset_0.z *= scale_collision.z;
			}

			// Remove flag in case game reads EtcModelId somewhere else...
			pEts->expansion_Flag_3 = 0;
		}
	}
	return ret;
}

void re4t::init::ModExpansion()
{
	// Hook ESL-loading functions so we can add extended scale/speed parameters
	auto pattern = hook::pattern("52 66 89 45 E4 66 89 4D F6 E8");
	auto EmSetEvent_thunk = (uint8_t*)injector::GetBranchDestination(pattern.count(1).get(0).get<uint32_t>(9)).as_int();
	ReadCall(EmSetEvent_thunk, EmSetEvent);
	InjectHook(EmSetEvent_thunk, EmSetEvent_Hook, HookType::Jump);

	pattern = hook::pattern("6A 01 6A 32 E8 ? ? ? ? 83 C4 20");
	auto EmSetFromList2_thunk = (uint8_t*)injector::GetBranchDestination(pattern.count(1).get(0).get<uint32_t>(4)).as_int();
	ReadCall(EmSetFromList2_thunk, EmSetFromList2);
	InjectHook(EmSetFromList2_thunk, EmSetFromList2_Hook, HookType::Jump);

	pattern = hook::pattern("D9 98 7C 03 00 00 8B 42 10");
	auto EmSetFromList_mov = pattern.count(1).get(0).get<uint8_t>(6);
	InjectHook(EmSetFromList_mov, EmSetFromList_Hook_Trampoline, HookType::Call);

	// Hook ETS set function so we can update cEm scale value from the ETS data
	// (why doesn't game do this already? ETS data already has a field specifically for scale...)
	pattern = hook::pattern("0F B7 46 02 8D 0C 40 56 8D 0C 8D ? ? ? ? E8 ? ? ? ?");
	auto cEtcTbl__RegistData_thunk = (uint8_t*)injector::GetBranchDestination(pattern.count(1).get(0).get<uint32_t>(0xF)).as_int();
	ReadCall(cEtcTbl__RegistData_thunk, cEtcTbl__RegistData);
	InjectHook(cEtcTbl__RegistData_thunk, cEtcTbl__RegistData_Hook, HookType::Jump);

	// Patch ETS-loading func to read EtcModelNo_2 as byte
	// which gives us a spare byte to use as a flag to change how scale values are read
	// (game only allows EtcModelNo_2 values 0x40 and below anyway, so the byte was pretty much wasted...)
	pattern = hook::pattern("51 0F B7 46 02");
	Patch(pattern.count(1).get(0).get<uint8_t>(2), uint8_t(0xB6)); // change "movzx eax, word ptr" -> movzx eax, byte ptr"
}

// ===== Plugin da live =====
extern int paramLoadSaveSlot; // CommandLine.cpp
// Rosa: ganado com nome. 500 curtidas: Dr. Salvador. Capivara: Verdugo. Seguiu: Garrador. Galaxia: carrega o save 20.
// Gravar (perto do inimigo): F9 motosserra, F5 Verdugo, F11 Garrador.
// Testar: F8 ganado, F10 motosserra, F6 Verdugo, F7 Garrador. (Galaxia nao tem tecla, para nao apertar sem querer)
namespace live_spawn
{
	const char* SALVADOR = "salvador.bin";
	std::atomic<int> ganados{ 0 };     // pedidos esperando
	std::atomic<int> motosserras{ 0 };
	std::atomic<int> verdugos{ 0 };
	const char* VERDUGO = "verdugo.bin";
	int vez = 0;
	const char* GARRADOR = "garrador.bin";
	std::atomic<int> garradores{ 0 };
	std::atomic<bool> reiniciar{ false };

	// Nomes enviados pelo programa do TikTok (memoria compartilhada)
	struct Nomes { uint32_t escritos; char nome[64][48]; };
	Nomes* nomes = nullptr;
	uint32_t lidos = 0;

	struct Etiqueta { cEm* em; uint32_t guid; std::string nome; };
	std::vector<Etiqueta> etiquetas;

	bool Ler(const char* arquivo, EM_LIST& dados)
	{
		FILE* f = nullptr;
		if (fopen_s(&f, arquivo, "rb") != 0 || !f)
			return false;
		bool ok = fread(&dados, sizeof(dados), 1, f) == 1;
		fclose(f);
		return ok;
	}

	void Gravar(const char* arquivo)
	{
		if (!GlobalPtr() || !PlayerPtr() || !EmMgrPtr())
			return;
		cEm* em = EmMgrPtr()->GetClosestEm(true, true, true, true);
		FILE* f = nullptr;
		if (!em || fopen_s(&f, arquivo, "wb") != 0 || !f)
		{
			MessageBeep(MB_ICONERROR);
			return;
		}
		EM_LIST dados = GlobalPtr()->Em_list_5410[em->emListIndex_3A0];
		fwrite(&dados, sizeof(dados), 1, f);
		fclose(f);
		MessageBeep(MB_OK);
	}

	// Falso em menu, inventario, morte e cenas
	bool PodeCriar()
	{
		if (!GlobalPtr() || !PlayerPtr() || GlobalPtr()->playerHpCur_4FB4 <= 0)
			return false;
		if (SubScreenWk->open_flag_2C != 0)
			return false;
		return !EvtMgr->IsAliveEvt(EvtMgr->NowExeEvtName_1C, 0, AliveEvtType::AliveEvtTypeNormal);
	}

	// Procura um ganado comum na lista da area atual
	bool GanadoDaArea(EM_LIST& dados)
	{
		EM_LIST chefe = {};
		bool temChefe = Ler(SALVADOR, chefe);
		auto pG = GlobalPtr();
		for (int i = 0; i < 256; i++)
		{
			EM_LIST& e = pG->Em_list_5410[i];
			if (e.room_18 != pG->curRoomId_4FAC || !IsGanado(uint8_t(e.id_1)) || uint8_t(e.id_1) == 0x1B || uint8_t(e.id_1) == 0x1C) // sem Garrador
				continue;
			if (temChefe && e.id_1 == chefe.id_1 && e.type_2 == chefe.type_2 && e.Character_B == chefe.Character_B)
				continue;
			dados = e;
			return true;
		}
		return false;
	}

	cEm* Criar(EM_LIST& dados)
	{
		auto pattern = hook::pattern("52 66 89 45 E4 66 89 4D F6 E8");
		if (pattern.size() != 1)
			return nullptr;
		typedef cEm* (__cdecl* EmSet_Fn)(EM_LIST*);
		auto criar = (EmSet_Fn)injector::GetBranchDestination(pattern.count(1).get(0).get<uint32_t>(9)).as_int();

		// A lista guarda a posicao dividida por 10
		Vec pos = PlayerPtr()->pos_94;
		dados.s_pos_C.x = int16_t(pos.x / 10.0f) + 400;
		dados.s_pos_C.y = int16_t(pos.y / 10.0f);
		dados.s_pos_C.z = int16_t(pos.z / 10.0f) + (vez++ % 3 - 1) * 150;
		dados.room_18 = GlobalPtr()->curRoomId_4FAC;
		dados.be_flag_0 = EM_BE_FLAG(EM_BE_FLAG_ALIVE | EM_BE_FLAG_SET);
		return criar(&dados);
	}

	// Cria no maximo um de cada por vez; o resto continua na fila
	void Processar()
	{
		if (!PodeCriar())
			return;
		static EM_LIST comum;
		static EM_LIST chefe;
		if (ganados > 0 && GanadoDaArea(comum))
		{
			cEm* em = Criar(comum);
			if (em && em->IsValid())
			{
				std::string nome;
				if (nomes && lidos != nomes->escritos)
				{
					const char* n = nomes->nome[lidos++ % 64];
					nome.assign(n, strnlen(n, 48));
				}
				if (!nome.empty())
					etiquetas.push_back({ em, em->guid_F8, nome });
			}
			ganados--;
		}
		if (motosserras > 0 && Ler(SALVADOR, chefe))
		{
			Criar(chefe);
			motosserras--;
		}
		static EM_LIST verdugo;
		if (verdugos > 0 && Ler(VERDUGO, verdugo))
		{
			Criar(verdugo);
			verdugos--;
		}
		static EM_LIST garrador;
		if (garradores > 0 && Ler(GARRADOR, garrador))
		{
			Criar(garrador);
			garradores--;
		}
	}

	// Volta ao titulo e carrega o save 20 (feito no comeco do jogo): reseta armas, itens e progresso
	const int SAVE_DO_INICIO = 20;
	void Reiniciar()
	{
		if (!reiniciar || !PodeCriar())
			return;
		reiniciar = false;
		etiquetas.clear();
		ganados = 0;
		motosserras = 0;
		verdugos = 0;
		garradores = 0;
		paramLoadSaveSlot = SAVE_DO_INICIO;
		FlagSet(GlobalPtr()->Flags_SYSTEM_0_54, uint32_t(Flags_SYSTEM::SYS_SOFT_RESET), true);
	}

	void Desenhar()
	{
		if (!PodeCriar())
			return;
		auto pG = GlobalPtr();
		ImVec2 tela = ImGui::GetIO().DisplaySize;
		for (size_t i = 0; i < etiquetas.size();)
		{
			Etiqueta& e = etiquetas[i];
			if (!e.em->IsValid() || e.em->guid_F8 != e.guid || e.em->hp_324 <= 0)
			{
				etiquetas.erase(etiquetas.begin() + i);
				continue;
			}
			Vec pos = e.em->pos_94;
			pos.y += 2000.0f; // acima da cabeca
			Vec p;
			if (WorldToScreen(pos, p, pG->Camera_74.v_mat_30, pG->Camera_74.CamPoint_A4.Fovy_1C, tela.x, tela.y))
			{
				ImVec2 t = ImGui::CalcTextSize(e.nome.c_str());
				ImVec2 onde(p.x - t.x / 2, p.y);
				auto lista = ImGui::GetBackgroundDrawList();
				lista->AddRectFilled(ImVec2(onde.x - 6, onde.y - 3), ImVec2(onde.x + t.x + 6, onde.y + t.y + 3), IM_COL32(0, 0, 0, 170), 4.0f);
				lista->AddText(onde, IM_COL32(255, 220, 80, 255), e.nome.c_str());
			}
			i++;
		}
	}

	DWORD WINAPI Escutar(LPVOID)
	{
		HANDLE sinal = CreateSemaphoreA(nullptr, 0, 50, "RE4LiveSalvador");
		HANDLE sinalGG = CreateSemaphoreA(nullptr, 0, 50, "RE4LiveGanado");
		HANDLE sinalV = CreateSemaphoreA(nullptr, 0, 50, "RE4LiveVerdugo");
		HANDLE sinalGa = CreateSemaphoreA(nullptr, 0, 50, "RE4LiveGarrador");
		HANDLE sinalR = CreateSemaphoreA(nullptr, 0, 1, "RE4LiveReiniciar");
		HANDLE mapa = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Nomes), "RE4LiveNomes");
		if (mapa)
			nomes = (Nomes*)MapViewOfFile(mapa, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Nomes));
		if (nomes)
			lidos = nomes->escritos;
		Sleep(10000); // espera o re4_tweaks terminar de iniciar
		int espera = 0;
		while (true)
		{
			Sleep(100);
			while (WaitForSingleObject(sinal, 0) == WAIT_OBJECT_0)
				motosserras++;
			while (WaitForSingleObject(sinalGG, 0) == WAIT_OBJECT_0)
				ganados++;
			if (GetAsyncKeyState(VK_F8) & 1)
				ganados++;
			if (GetAsyncKeyState(VK_F9) & 1)
				Game_ScheduleInMainThread([] { Gravar(SALVADOR); });
			if (GetAsyncKeyState(VK_F5) & 1)
				Game_ScheduleInMainThread([] { Gravar(VERDUGO); });
			if (GetAsyncKeyState(VK_F6) & 1)
				verdugos++;
			while (WaitForSingleObject(sinalV, 0) == WAIT_OBJECT_0)
				verdugos++;
			while (WaitForSingleObject(sinalGa, 0) == WAIT_OBJECT_0)
				garradores++;
			if (WaitForSingleObject(sinalR, 0) == WAIT_OBJECT_0)
				reiniciar = true;
			if (GetAsyncKeyState(VK_F11) & 1)
				Game_ScheduleInMainThread([] { Gravar(GARRADOR); });
			if (GetAsyncKeyState(VK_F7) & 1)
				garradores++;
			if (GetAsyncKeyState(VK_F10) & 1)
				motosserras++;
			if (++espera >= 10 && (ganados > 0 || motosserras > 0 || verdugos > 0 || garradores > 0 || reiniciar))
			{
				espera = 0;
				Game_ScheduleInMainThread([] { Reiniciar(); Processar(); });
			}
		}
	}

	struct Iniciar
	{
		Iniciar() { CloseHandle(CreateThread(nullptr, 0, Escutar, nullptr, 0, nullptr)); }
	} iniciar;
}

void LiveDesenharNomes() { live_spawn::Desenhar(); }
