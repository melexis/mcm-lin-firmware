# WebSocket API Description

```json
{
  "id": <string>,           // optional
  "type": <string>,         // info|command|ack|error
  "payload": { ... }        // optional, message specific data
}
```

## Information Type

Request

```json
{
  "id": "my_message_id",
  "type": "info"
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "api_rev": 2,
    "model": "Melexis Compact Master LIN",
    "firmware_version": <string>
  }
}
```

## Command Type

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": <string>,
    "command": <string>,
    "params": { ... }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": { ... }
}
```

```json
{
  "id": "my_message_id",
  "type": "error",
  "payload": {
    "message": <string>
  }
}
```

### Bootloader

#### Chip Info

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "bootloader",
    "command": "chip_info",
    "params": {
      "manpow": <boolean>
    }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "project_id": <number>,
    "project_info": <array of numbers>
  }
}
```

#### Program Memory

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "bootloader",
    "command": "program",
    "params": {
      "hexfile": <string>,
      "memory": <string>,
      "manpow": <boolean>,
      "bitrate": <number>,
      "fullduplex": <boolean>,
      "txpin": <number>,
      "flashkeys": <array of numbers>
    }
  }
}
```

Memory key can have values `flash`, `nvram` or `eeprom`.

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": { }
}
```

#### Verify Memory

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "bootloader",
    "command": "verify",
    "params": {
      "hexfile": <string>,
      "memory": <string>,
      "manpow": <boolean>,
      "bitrate": <number>,
      "fullduplex": <boolean>,
      "txpin": <number>,
      "flashkeys": <array of numbers>
    }
  }
}
```

Memory key can have values `flash`, `nvram` or `eeprom`.

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": { }
}
```

### Power Output

#### Control

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "power_out",
    "command": "control",
    "params": {
      "switch_enable": <boolean>
    }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "switch_enabled": <boolean>,
    "supply_voltage": <number>,
    "bus_voltage": <number>,
    "slave_current": <number>
  }
}
```

#### Status

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "power_out",
    "command": "status"
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "switch_enabled": <boolean>,
    "supply_voltage": <number>,
    "bus_voltage": <number>,
    "slave_current": <number>
  }
}
```

### System

#### Wifi

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "system",
    "command": "wifi"
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "link_up": <boolean>,
    "ip": <number>,
    "netmask": <number>,
    "gateway": <number>,
  }
}
```

#### Identify

TBD

#### Reboot

TBD

### LIN

#### Wake Up

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "lin",
    "command": "l_ifc_wake_up",
    "params": {
      "pulse_time": <number>
    }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": { }
}
```

#### Handle Message On Bus

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "lin",
    "command": "handle_message_on_bus",
    "params": {
      "datalength": <number>,
      "m2s": <boolean>,
      "baudrate": <number>,
      "enhanced_crc": <boolean>,
      "frameid": <number>,
      "payload": <array of numbers>
    }
  }
}
```

Response (`m2s` = `true`)

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": { }
}
```

Response (`m2s` = `false`)

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "data": <array of numbers>
  }
}
```

#### Send Diagnostic Message

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "lin",
    "command": "ld_send_message",
    "params": {
      "nad": <number>,
      "baudrate": <number>,
      "delay_seg": <number>,
      "payload": <array of numbers>
    }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": { }
}
```

#### Receive Diagnostic Message

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "lin",
    "command": "ld_receive_message",
    "params": {
      "nad": <number>,
      "baudrate": <number>,
      "delay_seg": <number>
    }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "data": <array of numbers>
  }
}
```

#### Diagnostic Session

Request

```json
{
  "id": "my_message_id",
  "type": "command",
  "payload": {
    "endpoint": "lin",
    "command": "ld_diagnostic",
    "params": {
      "nad": <number>,
      "baudrate": <number>,
      "delay_seg": <number>,
      "payload": <array of numbers>
    }
  }
}
```

Response

```json
{
  "id": "my_message_id",
  "type": "ack",
  "payload": {
    "data": <array of numbers>
  }
}
```

## Connection Alive Check

Request

```json
{
  "__ping__": true
}
```

Response

```json
{
  "__pong__": true
}
```

