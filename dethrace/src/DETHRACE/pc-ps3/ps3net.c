#include "pd/net.h"

#include <string.h>

void ClearupPDNetworkStuff(void) {
}

void MATTMessageCheck(char* pFunction_name, tNet_message* pMessage, int pAlleged_size) {
    (void)pFunction_name;
    (void)pMessage;
    (void)pAlleged_size;
}

int GetMessageTypeFromMessage(char* pMessage_str) {
    (void)pMessage_str;
    return 0;
}

void MakeMessageToSend(int pMessage_type) {
    (void)pMessage_type;
}

int ReceiveHostResponses(void) {
    return 0;
}

int BroadcastMessage(void) {
    return 0;
}

int PDNetInitialise(void) {
    return -1;
}

int PDNetShutdown(void) {
    return 0;
}

void PDNetStartProducingJoinList(void) {
}

void PDNetEndJoinList(void) {
}

int PDNetGetNextJoinGame(tNet_game_details* pGame, int pIndex) {
    (void)pGame;
    (void)pIndex;
    return 0;
}

void PDNetDisposeGameDetails(tNet_game_details* pDetails) {
    (void)pDetails;
}

int PDNetHostGame(tNet_game_details* pDetails, char* pHost_name, void** pHost_address) {
    (void)pDetails;
    (void)pHost_name;
    (void)pHost_address;
    return -1;
}

int PDNetJoinGame(tNet_game_details* pDetails, char* pPlayer_name) {
    (void)pDetails;
    (void)pPlayer_name;
    return -1;
}

void PDNetLeaveGame(tNet_game_details* pDetails) {
    (void)pDetails;
}

void PDNetHostFinishGame(tNet_game_details* pDetails) {
    (void)pDetails;
}

tU32 PDNetExtractGameID(tNet_game_details* pDetails) {
    (void)pDetails;
    return 0;
}

tPlayer_ID PDNetExtractPlayerID(tNet_game_details* pDetails) {
    (void)pDetails;
    return 0;
}

void PDNetObtainSystemUserName(char* pName, int pMax_length) {
    if (pMax_length > 0) {
        strncpy(pName, "PS3", pMax_length - 1);
        pName[pMax_length - 1] = '\0';
    }
}

int PDNetSendMessageToPlayer(tNet_game_details* pDetails, tNet_message* pMessage, tPlayer_ID pPlayer) {
    (void)pDetails;
    (void)pMessage;
    (void)pPlayer;
    return -1;
}

int PDNetSendMessageToAllPlayers(tNet_game_details* pDetails, tNet_message* pMessage) {
    (void)pDetails;
    (void)pMessage;
    return -1;
}

tNet_message* PDNetGetNextMessage(tNet_game_details* pDetails, void** pSender_address) {
    (void)pDetails;
    if (pSender_address != NULL) {
        *pSender_address = NULL;
    }
    return NULL;
}

tNet_message* PDNetAllocateMessage(tU32 pSize, tS32 pSize_decider) {
    (void)pSize;
    (void)pSize_decider;
    return NULL;
}

void PDNetDisposeMessage(tNet_game_details* pDetails, tNet_message* pMessage) {
    (void)pDetails;
    (void)pMessage;
}

void PDNetSetPlayerSystemInfo(tNet_game_player_info* pPlayer, void* pSender_address) {
    (void)pPlayer;
    (void)pSender_address;
}

void PDNetDisposePlayer(tNet_game_player_info* pPlayer) {
    (void)pPlayer;
}

int PDNetSendMessageToAddress(tNet_game_details* pDetails, tNet_message* pMessage, void* pAddress) {
    (void)pDetails;
    (void)pMessage;
    (void)pAddress;
    return -1;
}

int PDNetInitClient(tNet_game_details* pDetails) {
    (void)pDetails;
    return -1;
}

int PDNetGetHeaderSize(void) {
    return 0;
}
