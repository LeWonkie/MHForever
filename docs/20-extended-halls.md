# Extended halls and the quest board

`--extended-halls` (the launcher's "Extended halls" setting) starts the game in the room `EXTHA11S`, where a hall holds up
to 20 hunters. The game itself sees at most three other hunters at a time: the players of the party a hunter is in
(a quest's host gives the seats, `adhoc_hub_seats.hpp`); everybody else in the hall is drawn as a figurant. Only the
European release (ULES01213, v1.01) is supported. Use classic halls to play with the official
MHForever 0.17.1 client, PSP or PPSSPP.

## Quest board

The board sends targeted list and detail requests through MHForever. Each page contains up to
four quests. Press Triangle in front of the board and then Square to open the next page.
Viewing the board leaves the host's seats available. Signing up makes the game show the
corresponding quest peers.
The departure handshake keeps those seats alive until the game has finished loading the hunt.

This branch keeps the 19-figurant pool from Dexter's merged work. `--hall-no-group` uses
the room `NGHALL01` and also enables observation of readiness. `--extended-halls` uses
`EXTHA11S`. Players in an extended hall should use the same Hall build and mode.
