# 20 — Extended halls: the quest board, review status and known limits

`--extended-halls` (the launcher's "Extended halls" setting) starts the game in the room `EXTHA11S`, where a hall holds up
to 20 hunters. The game itself sees at most three other hunters at a time: the players of the party a hunter is in
(a quest's host gives the seats, `adhoc_hub_seats.hpp`); everybody else in the hall is drawn as a figurant. Only the
European release (ULES01213, v1.01) is supported, and extended halls do not meet unmodified PSP or PPSSPP clients;
normal halls stay compatible.

## Windows nine-client test branch

On `hall-windows-nine`, the board sends targeted list and detail requests through MHForever.
Closing and reopening goes to the next page. Browsers do not take seats in a host's party.
Only confirmed signup can make the game show the corresponding quest peers.
The departure handshake keeps those seats alive until the game has finished loading the hunt.

This branch keeps the 19-figurant pool from Dexter's merged work. The Windows test kit starts nine
clients with isolated save copies. `--hall-no-group` uses the test room `NGHA1101` and enables
readiness logs. The default `--extended-halls` uses `EXTHA11S`. Test with the same revision
and mode on each client.
