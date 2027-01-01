# The recordings of REC-PLAY

Cuts of sounds from freesound.org, each under CC0 1.0 (public domain): no credit is asked for, here is where they come from.

| Files | What | Freesound |
|---|---|---|
| bottle1-4 | blown bottles | 395587, BeeProductive |
| glass1, glass2 | singing wine glass, F4 and Bb4 | 256223 and 256240, spectral9 |
| glass3 | singing wine glass | 447779, Anthousai |
| vibes1-4 | bowed vibraphone | 254349, cmorris035 |
| crotale1-3 | bowed crotales | 254346, cmorris035 |
| cello1 | cello section, F#2 | 372826, sgossner |
| chair1 | creaking wood | 590150, Greg_Surr |
| horn1-4 | horn, held | 373257, 373258, 373255, 373248, sgossner |
| flute1-4 | flute with vibrato | 373292, 373298, 373293, 373295, sgossner |
| harp1-5 | harp | 373564, 373567, 373565, 373568, 373560, sgossner |
| bass1-3 | double bass, plucked | 373054, 373055, 373046, sgossner |
| viola1-4 | violas, tremolo | 374484, 374478, 374486, 374481, sgossner |
| mute1-3 | trumpet with a mute | 374053, 374057, 374058, sgossner |
| trombone1-3 | trombone | 374040, 374034, 374032, sgossner |
| clarinet1-3 | clarinet | 372940, 372952, 372948, sgossner |
| marimba1-4 | marimba | 373579, 373577, 373583, 373581, sgossner |
| tube1-3 | tubular bells | 374273, 374275, 374272, sgossner |
| tongue1-5 | steel tongue drum | 497849, tosha73 |
| harmonium1-4 | harmonium | 330410, donyaquick |
| violins1-4 | violins | 374588, 374596, 374598, 374594, sgossner |
| ebow1, ebow2 | electric guitar with an e-bow | 34616 and 43474, symfonysid |
| voices1 | voices | 764330, ShaneVincent |
| kalimba1 | kalimba | 331047, foochie_foochie |
| kalimba2-4 | kalimba | 415104, gusgus26 |
| toybell1-4 | toy glockenspiel | 420501, mooncubedesign |
| upright1-4 | old upright piano, very soft | 374621, 374666, 374630, 374624, sgossner |

Mono, 32 kHz, cut from the site's listening files. The fall of a note is held up by up to 15 dB (8 dB for what is
plucked or struck), so that a loop of its tail stays about as loud, and the files are 15.6 dB down, so that they pack smaller (`Recordings::gain`). They are FLAC as
`engine/fnaFlac.h` writes it. The note each one sounds is in `engine/fnaRecordings.cpp`. `make.cmake` compiles them in.
