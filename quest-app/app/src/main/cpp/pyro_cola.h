#pragma once
// Cuadros de PyroWave ya descomprimidos que esperan su turno para mostrarse (sin GPU: se puede probar en la Mac)
#include <deque>

/// Si un cuadro tarda de más, el siguiente llega pegado a él: mostrando solo el más nuevo, la imagen se frenaba y después
/// saltaba. Acá esperan hasta dos y salen de a uno por cuadro del visor. Esa espera es demora, así que si durante
/// «PATIENCE» cuadros nunca hizo falta, se saltea uno y se vuelve a mostrar siempre el más nuevo
struct PyroQueue {
    static const int MAX = 2, PATIENCE = 216;   // (3 s a 72 Hz)
    std::deque<int> q;
    int spare = 0;                       // cuadros seguidos del visor en los que sobró uno
    bool started = false;
    int repeated = 0, jumped = 0, waited = 0;   // para el registro: sin cuadro nuevo, sin mostrar, mostrados con otro esperando

    /// Entra uno nuevo. Devuelve el que ya no se va a mostrar, o -1
    int push(int i) {
        q.push_back(i);
        if ((int)q.size() <= MAX) return -1;
        int old = q.front(); q.pop_front(); jumped++;
        return old;
    }
    /// El que toca mostrar, o -1 (sigue el anterior). drop: uno que se saltea, o -1
    int pop(int &drop) {
        drop = -1;
        if (q.empty()) { spare = 0; if (started) repeated++; return -1; }
        started = true;
        if (q.size() > 1 && ++spare > PATIENCE) { drop = q.front(); q.pop_front(); jumped++; spare = 0; }
        else if (q.size() == 1) spare = 0;
        if (q.size() > 1) waited++;
        int i = q.front(); q.pop_front();
        return i;
    }
};
