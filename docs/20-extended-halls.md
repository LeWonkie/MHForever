# 20 — Extended halls: the quest board, review status and known limits

`--extended-halls` (the launcher's "Extended halls" setting) starts the game in the room `EXTHA11S`, where a hall holds up
to 20 hunters. The game itself sees at most three other hunters at a time: the players of the party a hunter is in
(a quest's host gives the seats, `adhoc_hub_seats.hpp`); everybody else in the hall is drawn as a figurant. Only the
European release (ULES01213, v1.01) is supported, and extended halls do not meet unmodified PSP or PPSSPP clients;
normal halls stay compatible.

## Review status of the quest board

| # | Problem found in review | Status |
|---|---|---|
| 1 | A quest shown on the board could be unreachable: the board opened only three hosts, and the game's detail request (66/05) was not relayed | Fixed. The detail request and its answer now cross the party limits, the board stays open until the game's own question (66/01) is answered, and its pages follow the hosts' MAC order. The detail of every quest opens, three at a time. |
| 2 | The board's answer queue could block the game's reads (an oversize answer stayed at the head, nothing expired or was purged) | Fixed. Answers expire after 3 s, an oversize one is dropped, and the queue is emptied when the board closes, the quest is forgotten or the socket is deleted. |
| 3 | A hunter in no party has 19 other hunters to show as figurants; the client had 16 slots | Fixed: 19 slots (about 0.9 MB more of the user partition). Drawing 19 figurants on screen is not verified (see the limits). |
| 4 | Related: the queue could hold several answers for one host, and overflow dropped real quests | Fixed. One answer per host, the newest kept; covered by `test_adhoc_hub_seats`. |
| 5 | Related: a host the game already sees could be answered twice | Not reproduced: no duplicated row was seen. Left as it is. |
| 6 | Related: the board's pages used an index over a list that changes as quests lapse | Fixed. The next page starts after the last host peeked, in MAC order. |

## Known limits

- **Three quests per opening.** The game knows three other players at a time and ignores an answer from a sender that
  is not one of them, so the board lists three quests per opening and shows the next ones when it is opened again.
  Raising this would need the game's peer table to hold more than three others.
- **Guild Card exchange is not verified on the local bench.** All its copies share one save, so every card is the
  player's own, which the game appears to refuse. Testing it needs two different saves.
- **Nineteen figurants on screen is not verified.** The pool loads and the memory fits; the largest run so far had five
  windows.
- **Not yet verified in this series:** an item gift between figurants after returning to the hall, and a host whose
  seats are full while a visitor reads its quest.

## Test bench

Four hosts and one visitor: the visitor opens the board twice, reads the detail of the fourth host's quest and joins
it. Five local instances, `MHF_HUB_TRACE=1` for the message log. The unit tests run without game data.
