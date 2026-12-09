# Livestream Integration

Livestream Integration lets Twitch viewers spawn creatures, drop Nobelisks, bounce your Pioneer or start a firework show. You choose which effects chat can trigger. The mod and its bridge run **locally on your gaming PC**. **No paid service or hosted server is required.** Twitch handles the online chat and redemptions. Bits are optional.

**Start here for either app.** Install Livestream Integration in Satisfactory Mod Manager, enable mods and load a save as host. If your profile has the older Factory Live mod, disable it first. The bridge arms automatically when the world is ready. Run Lumia or Streamer.bot on that PC. This Livestream Integration 2.0.2 download is for Windows Steam build 523335 (Satisfactory 1.2.5.2) with SML 3.12.1.

**Choose your setup guide**

- **Using Lumia Stream?** [Go to Part 1](#part-1-set-up-lumia-stream) to install the plugin and pick ready-made commands and rewards.
- **Using Streamer.bot?** [Go straight to Part 2](#part-2-set-up-streamerbot) to connect directly to the mod and copy an example. You can skip Lumia entirely.

[![Watch the Nukem sequence in Satisfactory](https://lumi-con.com/factory-live/media/nukem-poster.jpg)](https://lumi-con.com/factory-live/media/nukem-demo.mp4)

[Watch Nukem in game](https://lumi-con.com/factory-live/media/nukem-demo.mp4) — one redeem sets off 250 Nobelisks. Watch for the nuclear blast at the end.

**Chaos is a stress test. We don’t recommend enabling it for normal gameplay or streaming. Large waves and high multipliers can freeze or crash Satisfactory. Use a separate save if you try it.**

## Part 1. Set up Lumia Stream

Lumia Stream connects Twitch chat commands, Channel Points and stream alerts to actions such as lighting changes. The **Satisfactory Stream Integration** plugin adds Satisfactory actions to that same dropdown.

1. In Lumia, connect your Twitch account under **Settings → Connections**.
2. Open **Settings → Plugins → Marketplace** and search for **Satisfactory Stream Integration**. Install **version 2.0.2 or later** for the bundled Clear Mobs command and enable the plugin. If you downloaded it separately, choose **Installed → Install Manually** and select your download.
3. Choose the bundled rewards you want. For a first stream, **Crabsolutely Hatching** gives viewers one Hatcher at 1× and **Boing Voyage** launches the Pioneer. Skip rewards you already have linked.
4. Open **Commands → Twitch Points**, review the point costs and click **Sync with Twitch**. Bits rewards have their own section under **Twitch Extensions**.

![Lumia’s Settings menu with Plugins selected](https://raw.githubusercontent.com/darylbwickham-design/FactoryLive/codex/livestream-integration-2.0.2/LivestreamIntegration/docs/images/lumia-plugins.png)

**Using Lumia Free?** Lumia 9.4 gives you eight chat-command slots. The four optional commands are `!chaos`, `!nukem`, `!resetdeaths` and `!clearmobs`. If all eight slots are full, remove one unused example under **Commands → Chat Commands** for each new command you want. If you already have the first three, import just **clearmobs** into one free slot.

**Clear Mobs** is a broadcaster-only command. Type `!clearmobs` in Twitch chat to clear queued Livestream Integration effects and despawn the creatures the mod is tracking. Cleanup runs in batches and an armed bridge stays armed.

**Only want redeems?** Skip the chat commands and keep all eight slots. The **18 Channel Point rewards** and **two Bits rewards**, Nukem (100 Bits) and Chaos (300 Bits), use separate reward slots. Import the ones you want.

### Make a reward that spawns one Hatcher

1. In **Commands → Twitch Points**, add a reward or edit **Crabsolutely Hatching**. Open **Completed Actions**.
2. Set **Action Source** to **Satisfactory Stream Integration** and **Type** to **Spawn Mob**.
3. For **Tier**, choose **Standard** (`standard`). For **Mob name**, choose **Flying Crab Hatcher** (`crab-hatcher`). Set **Quantity** to **1**.
4. Tick **Ignore stream multiplier** to *always* spawn exactly one. Leave it unticked to let chat raise the count. Click **Add** or **Update** if you changed the action, then **Done → Complete and Save**.

![Spawn Mob configured for one standard Crab Hatcher, with Ignore stream multiplier unticked](https://raw.githubusercontent.com/darylbwickham-design/FactoryLive/codex/livestream-integration-2.0.2/LivestreamIntegration/docs/images/spawn-mob.png)

**Quantity is the base count.** At 3×, a base of one Hatcher gives three Hatchers. Five Hogs give 15 Hogs. The bundled **Multiplier +1** reward costs 2,000 points and can be redeemed 14 times per stream, raising 1× to 15×.

**Want a surprise?** Pick a tier first. The **Mob name** menu updates to show its available choices. For a random elite, choose **Elite → Random in this tier**. For any type of Spitter, choose **Any hostile tier → Random spitter**. Choose **Peaceful wildlife** for Doggos, Beans and other wildlife. A Manta is limited to one per action, including the multiplier.

### Give other events an effect

Use the same **Action Source** and choose the **Type** for the event you want.

| Stream event | Lumia action | Example |
| --- | --- | --- |
| New subscriber | Play Fireworks Show | Pick **Fan** for nine bursts in front of the Pioneer. |
| Channel Point reward | Drop Nobelisk | Pick **Pulse** and set the quantity to **1**. |
| Channel Point reward | Pioneer Pop | Pick **5×** for a bounce or **20×** for a launch that can kill the Pioneer on landing. |
| Channel Point reward | Drop Random Equipment / Turn Pioneer Around | Make the Pioneer drop an equipped item or turn around. |
| Factory power prank | Brownout | Put a single connected, switched-on power switch on the target circuit, name it **Brownout**, and set the duration to **12** seconds. |
| Nukem | Nobelisk Chaos | Start the 250-Nobelisk sequence shown above. |

## Part 2. Set up Streamer.bot

Streamer.bot can send the same effects directly. Start with **one Hatcher**. Once it works, duplicate the action and change two values to make another reward.

1. Connect your Twitch broadcaster account in Streamer.bot. Create an action called **Spawn one Hatcher**.
2. Add two **Set Argument** sub-actions. Name the first `flPath` and give it the value `/v1/mobs/crab-hatcher`. Name the second `flBody` and give it `{"qty":1}`. Enter the examples as text exactly as shown.
3. Under those two sub-actions, add **Execute C# Code**. Replace the editor contents with the code below and click **Save and Compile**. If the editor asks for references, add `System.Net.Http.dll` and `Newtonsoft.Json.dll`. [Streamer.bot HTTP guide](https://docs.streamer.bot/examples/http-post)
4. Add a **Twitch → Channel Reward → Reward Redemption** trigger and choose the Twitch reward you want to use. For a chat command, use **Command Triggered** and select your command instead. If you also use Lumia, give each reward one handler so a single redemption fires once.

The code reads the address and token from the bridge’s local `link.json`. You don’t need to type a token or open a router port. A successful spawn request returns **202** when queued. The picker also returns the name it chose in `selectedMob`.

```csharp
using System;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using Newtonsoft.Json.Linq;

public class CPHInline
{
    private static readonly HttpClient Client = new HttpClient(
        new HttpClientHandler { UseProxy = false, AllowAutoRedirect = false })
        { Timeout = TimeSpan.FromSeconds(5) };

    public bool Execute()
    {
        try
        {
            if (!CPH.TryGetArg("flPath", out string path) ||
                string.IsNullOrEmpty(path) || !path.StartsWith("/v1/", StringComparison.Ordinal))
            {
                CPH.LogError("Livestream Integration needs a flPath starting with /v1/.");
                return false;
            }

            string directory = Environment.GetEnvironmentVariable("FACTORYLIVE_CHAOS_HOME");
            if (string.IsNullOrEmpty(directory))
                directory = Path.Combine(Environment.GetFolderPath(
                    Environment.SpecialFolder.LocalApplicationData), "FactoryLiveChaos");
            var link = JObject.Parse(File.ReadAllText(Path.Combine(directory, "link.json")));
            bool readOnly = path == "/v1/mobs" || path == "/v1/presets" || path == "/v1/connection";
            var url = "http://127.0.0.1:" + (int)link["port"] + path;

            using (var request = new HttpRequestMessage(readOnly ? HttpMethod.Get : HttpMethod.Post, url))
            {
                request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", (string)link["webhookToken"]);
                if (!readOnly)
                {
                    if (!CPH.TryGetArg("flBody", out string body))
                    {
                        CPH.LogError("Livestream Integration needs a flBody containing the JSON from the table.");
                        return false;
                    }
                    var payload = JObject.Parse(body);
                    if (CPH.TryGetArg("redemptionId", out string id) && !string.IsNullOrEmpty(id))
                        payload["eventId"] = id;
                    request.Content = new StringContent(payload.ToString(), Encoding.UTF8, "application/json");
                }
                using (var response = Client.SendAsync(request).GetAwaiter().GetResult())
                {
                    string result = response.Content.ReadAsStringAsync().GetAwaiter().GetResult();
                    CPH.LogInfo("Livestream Integration " + (int)response.StatusCode + " " + result);
                    return response.IsSuccessStatusCode;
                }
            }
        }
        catch (Exception error)
        {
            CPH.LogError("Livestream Integration: " + error.Message);
            return false;
        }
    }
}
```

### Copy a route and its matching body

Use the middle column for `flPath` and the last column for `flBody`. Direct requests default to **1×**. To deliberately multiply a creature spawn, include `"multiplier":3`, for example. Streamer.bot and Lumia maintain their own variables.

| Effect | flPath | flBody |
| --- | --- | --- |
| One standard Hatcher | `/v1/mobs/crab-hatcher` | `{"qty":1}` |
| Two small Stingers | `/v1/mobs/stinger` | `{"qty":2}` |
| One Elite Stinger | `/v1/mobs/elite-stinger` | `{"qty":1}` |
| Two Hogs at 3× (six total) | `/v1/mobs/hog` | `{"qty":2,"multiplier":3}` |
| One random elite | `/v1/mobs/pick` | `{"tier":"elite","selection":"random","qty":1}` |
| One random Spitter, any tier | `/v1/mobs/pick` | `{"tier":"any","selection":"family:spitter","qty":1}` |
| One Lizard Doggo | `/v1/mobs/lizard-doggo` | `{"qty":1}` |
| One Pulse Nobelisk | `/v1/trigger` | `{"entityId":"nobelisk","variant":1,"qty":1}` |
| Five spaced Nuclear Nobelisks | `/v1/trigger` | `{"preset":"nuke-carpet"}` |
| Turn the Pioneer around | `/v1/trigger` | `{"preset":"turn-around"}` |
| Drop a random equipped item | `/v1/trigger` | `{"preset":"equipment-drop"}` |
| Creature Roulette / Surprise Me | `/v1/trigger` | `{"preset":"creature-roulette"}` or `{"preset":"surprise-me"}` |
| Bounce / high launch | `/v1/hooks/pioneer-pop` | `{"strength":"5x"}` or `{"strength":"20x"}` |
| Subscription fireworks | `/v1/hooks/fireworks` | `{"show":"fan"}` |
| Five mixed fireworks | `/v1/hooks/fireworks` | `{"count":5}` |
| Switch off a named circuit for 12 seconds | `/v1/hooks/brownout` | `{"switchTag":"Brownout","durationSeconds":12}` |
| Nukem (250 Nobelisks) | `/v1/trigger` | `{"preset":"nobelisk-chaos"}` |
| Chaos (hostile mobs, stress test) | `/v1/trigger` | `{"preset":"chaos-mode"}` |

**Choosing a creature:** Use `/v1/mobs/NAME` for an exact mob, or `/v1/mobs/pick` to roll once and spawn the selected type. Picker tiers are `standard`, `advanced`, `elite`, `special`, `wildlife` and `any` (all hostile tiers). For a family, use `family:hog`, `family:spitter`, `family:stinger`, `family:hatcher` or `family:crab`.

**Choosing another effect:** Nobelisk variants are **0** standard, **1** pulse, **2** gas, **3** cluster and **4** nuclear. Firework shows are `fan` (9 bursts), `cascade` (12) and `finale` (18). Use `{"count":5}` for a mixed display of your own size, from 1 to 25. Brownouts accept 1–30 seconds.

**See what your installed game supports:** Duplicate your action and change `flPath` to `/v1/mobs`. The same code makes a read-only request and writes the result to the Streamer.bot log. Each entry gives the creature’s name, family (`entityId`), tier, endpoint and whether it is currently available. Use `/v1/presets` for preset IDs, counts, cooldowns and numbered variants, or `/v1/connection` to check whether the host world is ready and the bridge armed.

Pioneer and Lizard Doggo character models in the mod icon © Coffee Stain Studios.
