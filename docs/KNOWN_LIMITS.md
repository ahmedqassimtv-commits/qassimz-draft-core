# Known limits

Things the program does not do yet, stated where a user or a reviewer will meet them. Each entry says what is
missing, what happens instead, and where in the program the user sees it. An entry leaves this list when the work
lands, not when it is planned.

| What | What happens now | Where it shows |
|---|---|---|
| **Auto Ducking keys on all the other audio tracks at once.** Premiere lets you name the track that does the ducking (the dialogue); here the key is everything else that is playing. | The selected clip is ducked wherever any other audio track is above the threshold. With a music bed on one track and dialogue on another this is what a user wants; with two other tracks it ducks under the sum of them, and there is no way to say "only under the dialogue". | Clip > Audio Options > Auto Ducking. The dialog says it in its own words: "Ducks under all the other audio tracks: the key is everything else playing, not a track you name." A key-track picker is its own piece of work, not a widening of this one. |
