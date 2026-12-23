// Contrat entre Atlas Menu et un mod. Copié tel quel dans chaque mod : modifier VI_Menu/src/atlas_link.h, puis recopier.
// Appelé depuis le fil d'affichage d'Atlas Menu : ne pas attendre, n'appeler ni le jeu ni VISE.
#pragma once
#include <stdint.h>
#include <wchar.h>
typedef struct {
    uint32_t size;
    const wchar_t *name[2]; // français, anglais
    int rows;
    int (*row)(int i, int language, wchar_t label[48], wchar_t value[32]); // 1 = action, sans valeur ; 0 = réglage
    int (*turn)(int i, int way, int repeat); // way : -1 Gauche, 1 Droite, 0 Entrée ; retour 1 = fermer Atlas Menu
    int (*busy)(void); // 1 = le mod se sert du clavier, Atlas Menu ne s'ouvre pas
} atlas_link;
typedef const atlas_link *(*atlas_link_fn)(void); // export « atlas_link_v1 » ; NULL si le mod est inactif
typedef int (*atlas_alive_fn)(void); // export « atlas_menu_alive » d'Atlas_Menu.asi
