// Copiaza in secrets.h (ignorat de git) si pune un secret unic per placa.
// Genereaza unul cu: python3 -c "import secrets; print(secrets.token_urlsafe(24))"
#pragma once
#define STATION_SECRET "schimba-ma"

// Cheia canalului IR (cripteaza simbolul (a,b) din fiecare puls). Aceeasi valoare in eve/bob/secrets.h.
// Genereaza una la fel ca STATION_SECRET.
#define K_LINK "schimba-ma-si-pe-mine"
