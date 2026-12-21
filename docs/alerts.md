# Alerts: Telegram and MQTT

Status: implemented in the `s3` firmware (MC-C6). Not yet tested against a
real bot or broker.

The decision never waits for the network. Events (alarm raised or cleared,
learning done or failed) are written to the flash event log first; a separate
`notify` task sends them. Each channel keeps the sequence number of the next
event it has to deliver in NVS (namespace `notify`), so:

- events raised while Wi-Fi or the broker is down are sent when it comes back
  (up to the 32 newest pending ones per pass);
- a reboot does not resend what was already delivered;
- turning a channel on for the first time does not replay the old log.

Boot and "learning started" events are logged but not sent.

## Telegram

1. Create a bot with @BotFather and copy its token.
2. Send any message to the bot, then read your chat id from
   `https://api.telegram.org/bot<token>/getUpdates`.
3. In the panel settings, fill **Telegram bot token** and **Telegram chat id**,
   save, and press **Send test alert**. The panel shows the result of the last
   request (`ok`, `http 401`, `error ...`).

Messages go over HTTPS to `api.telegram.org`, checked with the ESP-IDF
certificate bundle. A 429 or 5xx answer, or no connection, is retried every
2 s; any other 4xx (wrong token or chat id) drops that event and logs a
warning, so a typo does not block the queue. Example:

```text
machine-copilot 3FA2: ALARM
possible imbalance (rotation_1x +6.2 sigma)
drift 5.50, alarm above 3.90, state working
```

The token is stored in NVS in clear text and never returned by the API
(`/api/config` only says whether it is set). In the settings form, an empty
token field keeps the stored one and `-` clears it.

## MQTT and Home Assistant

Set **MQTT broker** to `mqtt://host:1883` (or `mqtts://host:8883`, checked
against the certificate bundle) and, if needed, user and password. Any change
of broker or credentials restarts the client. `<id>` below is the last two MAC
bytes, the same suffix as the setup access point.

| Topic | Retained | Content |
|---|---|---|
| `machine-copilot/<id>/availability` | yes | `online`, or `offline` as last will |
| `machine-copilot/<id>/state` | no | every 10 s: state, alarm, EWMA, D, `T_on`, hint, temperatures, model ready, learning phase |
| `machine-copilot/<id>/event` | no, QoS 1 | one JSON object per alert event, same fields as `/api/events` |
| `homeassistant/<component>/mc_<id>/<object>/config` | yes | discovery |

Home Assistant discovery creates one device, "machine-copilot `<id>`", with:
drift score, alarm (binary sensor, class `problem`), machine state, hint,
machine temperature and ambient temperature.
