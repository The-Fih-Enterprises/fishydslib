# FishyDsLib showcase bot

showcase_bot is a safe, command-driven tour of the bot-facing library. It uses bot_config.h and the existing examples/.env file.

Build and run from the repository root:

    cmake -S . -B build-showcase -DFISHYDS_ENABLE_EXAMPLES=ON
    cmake --build build-showcase --target showcase_bot
    ./build-showcase/examples/showcase_bot

Validate every showcase payload without connecting to Discord:

    ./build-showcase/examples/showcase_bot --self-test

After rebuilding, stop any older showcase process before starting the new binary; interaction callbacks must be acknowledged by the currently connected process within Discord's response window.

The configured bot needs the Message Content intent for prefix commands and the Server Members intent for the members command.

Components V2 gallery:

- `c2bt`: the flagship 40-component control center—hero hierarchy, workspace navigation, system-health cards, tailored ephemeral details, visual discovery, refresh/update behavior, and a customization modal
- `c2ui`: a deliberately restrained, 20-component visual experience with full-width photography, editorial spacing, one focused event card, progressive details, session selection, and a button → modal → confirmation journey
- `welcome`: publishes or updates a persistent ACI-style server landing page with the coral hero, private three-page Guide/Rules/Staff flows, partnership details, and cached member/presence counts
- `help` / `components`: interactive home page; its navigation buttons replace the message in place
- `c2layout`: Sections with three Text Displays, Thumbnail and Button accessories, nested Containers, and both Separator variants
- `c2controls`: all button styles, link and disabled buttons, a raw-modal escape hatch, multi-value String Select, and User/Role/Mentionable/Channel Selects
- `c2gallery`: a ten-item Media Gallery (the per-gallery maximum) with descriptions and a spoiler tile
- `c2theme`: four purpose-designed accent-color containers and an entire spoiler-protected container
- `c2flow`: a four-state typed interaction workflow driven by callback message updates
- `c2limits`: an exact 40-component payload with five full button rows and unique validated custom IDs

Other command groups:

- api: API-area overview
- ping/status/time: Gateway, runtime, snowflake, and formatting utilities
- me/guild/channel/channels/roles/members: typed REST models
- history/raw/serialize/message: raw JSON, parsing, typed serialization, and message models
- typing/react/presence: safe action and Gateway calls
- /fishy: application-command interaction response when DISCORD_CLIENT_ID is configured

Persistent welcome hub configuration (all values are optional except the normal
`DISCORD_GUILD_ID` used for live counts):

    WELCOME_SERVER_NAME=ACI
    DISCORD_WELCOME_CHANNEL_ID=123456789012345678
    DISCORD_WELCOME_MESSAGE_ID=123456789012345678
    WELCOME_UPDATE_MINUTES=60
    WELCOME_IMAGE_PATH=/absolute/path/to/welcome-image.jpg

Run `!welcome` once to publish the page. The bot prints the created channel and
message IDs; placing both in `.env` makes that same canonical message survive
restarts. If only the channel is configured, `!welcome` creates the page there and
retains its ID for the current process. `WELCOME_UPDATE_MINUTES` is clamped to a
minimum of 60, and the displayed counts come from Discord's approximate guild
member/presence snapshot rather than an expensive full member listing.
`WELCOME_IMAGE_PATH` defaults to `examples/images(2).jpg`. The `!welcome`
command uploads it as `aci-welcome.jpg`, so Discord receives the local,
upscaled asset instead of the low-resolution Google thumbnail. Run the command
again after changing the file to replace the canonical message attachment.

The showcase does not automatically execute moderation, deletion, webhook creation, role mutation, bans, or other destructive routes. Those APIs remain available in client/dc_client.h and can be added as deliberate, permission-gated commands.
