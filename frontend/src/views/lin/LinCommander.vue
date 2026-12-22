<script setup>
import { onBeforeUnmount, onMounted, ref, shallowRef } from 'vue';
import { EthMcm } from '../../js/ethMcm.js';
import { lIfcWakeUp, lS2m, lM2s } from '../../js/linComm.js';
import { LinScript, frameTypeWakeUp, frameTypeS2M, frameTypeM2S } from '../../js/linScript.js';

import StatusMessage from '../../components/StatusMessage.vue';
import AppLogger from '../../components/AppLogger.vue';
import SlavePowerBar from '../../components/SlavePowerBar.vue';

const logContent = ref([]);
const linFile = ref(null);
const fileStatus = ref('No file loaded yet.');
const fileLoaded = ref(false);
const statusMsg = ref('');
const statusMsgIsError = ref(false);
const scheduleRunning = ref(false);
const delayTime = ref(50);

let linScript = null;
const master = shallowRef(null);
let connectPromise = null;
let isDisposed = false;
let schedulePosition = 0;

onMounted(async () => {
  isDisposed = false;
  try {
    await connectMaster();
  } catch (error) {
    console.log(error);
  }
});

onBeforeUnmount(async () => {
  isDisposed = true;
  stopSchedule();
  const conn = master.value;
  if (conn !== null && typeof (conn) !== 'undefined') {
    try {
      await conn.disableSlavePower();
    } catch {
      /* ignore error on unmount */
    }
    conn.disconnect();
    if (master.value === conn) {
      master.value = null;
    }
  }
});

function onFileChange (e) {
  const files = e.target.files || e.dataTransfer.files;
  linFile.value = null;
  if (!files.length) {
    return;
  }
  linFile.value = files[0];
}

function onLoadFile () {
  if (!linFile.value) {
    return;
  }
  statusMsg.value = '';
  statusMsgIsError.value = false;
  fileStatus.value = '';
  fileLoaded.value = false;
  linScript = new LinScript();
  linScript.on('error', function (error) {
    statusMsg.value = `LIN file reading failed with: ${error}`;
    fileStatus.value = 'No file loaded yet.';
    statusMsgIsError.value = true;
  });
  linScript.on('opened', function () {
    fileLoaded.value = true;
  });
  linScript.loadFile(linFile.value);
}

function connectMaster () {
  if (connectPromise !== null) {
    return connectPromise;
  }
  const conn = new EthMcm();
  conn.on('disconnect', function () {
    stopSchedule();
    if (master.value === conn) {
      master.value = null;
    }
  });
  connectPromise = conn.connect(location.hostname)
    .then(() => {
      if (isDisposed) {
        conn.disconnect();
        return Promise.reject(new Error('Component disposed'));
      }
      master.value = conn;
    })
    .catch((error) => {
      stopSchedule();
      if (master.value === conn) {
        master.value = null;
      }
      return Promise.reject(error);
    })
    .finally(() => {
      connectPromise = null;
    });
  return connectPromise;
}

function handleSequence (seqNr, frameNr = 0) {
  return new Promise(function (resolve, reject) {
    if (master.value === null || typeof (master.value) === 'undefined' || !master.value.isConnected()) {
      logInfo('Connecting...');
      connectMaster()
        .then(() => {
          handleSequence(seqNr)
            .then(() => { resolve(); })
            .catch((error) => { reject(error); });
        })
        .catch((error) => {
          stopSchedule();
          reject(error);
        });
    } else {
      const script = linScript.getScriptEntry(seqNr);
      const frame = script.frames[frameNr];
      const nextFrame = function () {
        frameNr += 1;
        if (frameNr < script.frames.length) {
          handleSequence(seqNr, frameNr).then(
            function () { resolve(); },
            function (error) { reject(error); }
          );
        } else {
          resolve();
        }
      };
      switch (frame.type) {
        case frameTypeWakeUp:
          lIfcWakeUp(master.value).then(
            function () {
              logInfo(`${script.name} : wake up pulse`);
              nextFrame();
            },
            function (error) {
              logError(`${script.name} : failed with ${error}`);
              nextFrame();
            }
          );
          break;
        case frameTypeS2M:
          lS2m(master.value, linScript.getBaudrate(), frame.enhancedCrc, frame.frameId, frame.datalength).then(
            function (data) {
              logInfo(`${script.name} : ${byteToHexStr(frame.frameId)} - ${payloadToHexStr(data)}`);
              nextFrame();
            },
            function (error) {
              logError(`${script.name} : ${byteToHexStr(frame.frameId)} - ${error}`);
              nextFrame();
            }
          );
          break;
        case frameTypeM2S:
          lM2s(master.value, linScript.getBaudrate(), frame.enhancedCrc, frame.frameId, frame.payload).then(
            function () {
              logInfo(`${script.name} : ${byteToHexStr(frame.frameId)} - ${payloadToHexStr(frame.payload)}`);
              nextFrame();
            },
            function (error) {
              logError(`${script.name} : ${byteToHexStr(frame.frameId)} - ${error}`);
              nextFrame();
            }
          );
          break;
      }
    }
  });
}

function startSchedule () {
  scheduleRunning.value = true;
  schedulePosition = 0;
  stepSchedule();
}

function stepSchedule () {
  if (scheduleRunning.value === true) {
    handleSequence(schedulePosition).then(
      function () {
        schedulePosition += 1;
        if (schedulePosition >= linScript.getScriptLength()) {
          schedulePosition = 0;
        }
        if (scheduleRunning.value === true) {
          const delayMs = Math.max(10, parseInt(delayTime.value, 10) || 50);
          setTimeout(function () {
            stepSchedule();
          }, delayMs);
        }
      },
      function (error) {
        logError(error);
      }
    );
  }
}

function stopSchedule () {
  scheduleRunning.value = false;
}

function byteToHexStr (byte) {
  return `0x${('0' + byte.toString(16).toUpperCase()).slice(-2)}`;
}

function payloadToHexStr (payload) {
  let result = '';
  for (let i = 0; i < payload.length; i++) {
    result += ` ${byteToHexStr(payload[i])}`;
  }
  return result;
}

function clearLogContent () {
  logContent.value = [];
}

function logInfo (message) {
  const time = new Date();
  const level = 'info';
  logContent.value.push({ time, level, message });
}

function logError (message) {
  const time = new Date();
  const level = 'error';
  logContent.value.push({ time, level, message });
}
</script>

<template>
  <div class="row">
    <div class="container">
      <br>
      <h1>LIN Commander</h1>
      <SlavePowerBar
        :master="master"
        :default-enabled="true"
      />
      <form>
        <input
          id="linFile"
          type="file"
          accept=".lin"
          @change="onFileChange"
        >
        <button
          type="button"
          class="btn btn-primary"
          :disabled="!linFile"
          @click="onLoadFile()"
        >
          Load LIN file
        </button>
      </form>
      <StatusMessage
        :is-error="statusMsgIsError"
        :message="statusMsg"
      />
    </div>
  </div>
  <div class="row">
    <div
      v-if="!fileLoaded"
      class="container"
    >
      {{ fileStatus }}
    </div>
    <div
      v-if="fileLoaded"
      class="container"
    >
      <br>
      <div class="row">
        <div class="col-md-4">
          <table
            id="schedule-table"
            class="table table-sm table-striped"
          >
            <thead>
              <tr>
                <th scope="col">
                  Schedule: {{ linScript.getSchedulename() }}
                </th>
                <th class="text-right">
                  <button
                    class="btn-font-awesome"
                    type="button"
                    title="Run Schedule"
                    :hidden="scheduleRunning"
                    @click="startSchedule()"
                  >
                    <font-awesome-icon icon="fa-solid fa-play" />
                  </button>
                  <button
                    class="btn-font-awesome"
                    type="button"
                    title="Stop Schedule"
                    :hidden="!scheduleRunning"
                    @click="stopSchedule()"
                  >
                    <font-awesome-icon icon="fa-solid fa-stop" />
                  </button>
                </th>
              </tr>
            </thead>
            <tbody>
              <tr
                v-for="index in linScript.getScriptLength()"
                :key="index"
                @click="handleSequence(index-1)"
              >
                <td class="align-middle">
                  {{ linScript.getScriptEntry(index-1).name }}
                </td>
                <td class="text-right">
                  <button
                    class="btn-font-awesome"
                    type="button"
                    title="Execute Sequence"
                  >
                    <font-awesome-icon icon="fa-solid fa-play" />
                  </button>
                </td>
              </tr>
            </tbody>
          </table>
          <form>
            <div class="form-group">
              <label for="txtDelay">Delay [ms]</label>
              <input
                id="txtDelay"
                v-model="delayTime"
                type="number"
                step="1"
                min="10"
                max="1000.0"
                class="form-control"
              >
            </div>
          </form>
        </div>
        <div class="col-md-8">
          <AppLogger
            :content="logContent"
            @clear="clearLogContent"
          />
        </div>
      </div>
    </div>
  </div>
</template>
