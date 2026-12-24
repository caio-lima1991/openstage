// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android.midi

import android.bluetooth.BluetoothAdapter
import android.content.Context
import android.content.pm.PackageManager
import android.media.midi.MidiDevice
import android.media.midi.MidiDeviceInfo
import android.media.midi.MidiManager
import android.media.midi.MidiDeviceStatus as AndroidMidiDeviceStatus
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.Process
import audio.openstage.android.audio.NativeStageMidiApi
import audio.openstage.android.audio.StageMidiNativeApi
import android.Manifest
import androidx.core.content.ContextCompat

data class MidiDeviceStatus(
    val id: Int,
    val name: String,
    val kind: String = "MIDI",
)

data class MidiConnectionState(
    val permissionGranted: Boolean = true,
    val active: Boolean = false,
    val devices: List<MidiDeviceStatus> = emptyList(),
    val nativeDeviceCount: Int = 0,
    val error: String? = null,
)

interface MidiDeviceTracker {
    fun start(engineHandle: Long, onState: (MidiConnectionState) -> Unit)
    fun stop()
    fun setPermissionGranted(granted: Boolean)
}

/**
 * Discovers USB/BLE/virtual MIDI devices through Android's MidiManager, opens
 * them on the Java side and hands the opened MidiDevice objects to AMidi in
 * native code. The native side owns the polling threads and lock-free MIDI
 * ingress queue.
 */
class AndroidMidiDeviceTracker(
    context: Context,
    private val nativeApi: StageMidiNativeApi = NativeStageMidiApi,
    private val hasBluetoothPermission: () -> Boolean = {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            ContextCompat.checkSelfPermission(
                context,
                Manifest.permission.BLUETOOTH_CONNECT,
            ) == PackageManager.PERMISSION_GRANTED
        } else {
            ContextCompat.checkSelfPermission(
                context,
                Manifest.permission.BLUETOOTH,
            ) == PackageManager.PERMISSION_GRANTED
        }
    },
) : MidiDeviceTracker {
    private val appContext = context.applicationContext
    private val midiManager: MidiManager? =
        appContext.getSystemService(MidiManager::class.java)
    private val handler = Handler(Looper.getMainLooper())

    private class OpenDevice(
        val info: MidiDeviceInfo,
        val device: MidiDevice,
        val status: MidiDeviceStatus,
    )

    private val opened = mutableMapOf<Int, OpenDevice>()
    private val pending = mutableSetOf<Int>()
    private var started = false
    private var engineHandle = 0L
    private var listener: ((MidiConnectionState) -> Unit)? = null
    private var permissionGranted = true
    private var lastError: String? = null

    private val callback = object : MidiManager.DeviceCallback() {
        override fun onDeviceAdded(device: MidiDeviceInfo) {
            refresh()
        }

        override fun onDeviceRemoved(device: MidiDeviceInfo) {
            handler.post {
                closeDevice(device.id)
                refresh()
            }
        }

        override fun onDeviceStatusChanged(status: AndroidMidiDeviceStatus) {
            handler.post { refresh() }
        }
    }

    override fun start(engineHandle: Long, onState: (MidiConnectionState) -> Unit) {
        handler.post {
            if (started && this.engineHandle == engineHandle) {
                // Idempotent restart after a native stream reopen: keep the
                // existing AMidi pollers instead of detaching and respawning
                // them (which could double-start polling threads).
                listener = onState
                emitState()
                return@post
            }
            if (started) {
                stopInternal(emit = false)
            }
            this.engineHandle = engineHandle
            listener = onState
            started = true
            lastError = null
            permissionGranted = hasBluetoothPermission()
            val manager = midiManager
            if (manager == null) {
                lastError = "Serviço MIDI indisponível neste dispositivo."
                emitState()
                return@post
            }
            try {
                manager.registerDeviceCallback(callback, handler)
            } catch (error: SecurityException) {
                lastError = "Permissão Bluetooth negada para MIDI BLE."
            } catch (error: RuntimeException) {
                lastError = "Falha ao registrar callback MIDI: ${error.message}"
            }
            refresh()
        }
    }

    override fun stop() {
        handler.post { stopInternal(emit = true) }
    }

    private fun stopInternal(emit: Boolean) {
        if (started) {
            try {
                midiManager?.unregisterDeviceCallback(callback)
            } catch (_: RuntimeException) {
            }
        }
        val ids = opened.keys.toList()
        for (id in ids) {
            closeDevice(id)
        }
        pending.clear()
        started = false
        if (emit) {
            emitState()
        }
        engineHandle = 0L
        listener = null
    }

    override fun setPermissionGranted(granted: Boolean) {
        handler.post {
            permissionGranted = granted
            if (granted) {
                lastError = null
            } else {
                lastError = "Permissão BLUETOOTH_CONNECT negada; MIDI BLE indisponível."
            }
            if (started) {
                refresh()
            } else {
                emitState()
            }
        }
    }

    private fun refresh() {
        if (!started) {
            return
        }
        val manager = midiManager
        if (manager == null) {
            lastError = "Serviço MIDI indisponível neste dispositivo."
            emitState()
            return
        }
        val infos = try {
            manager.devices.toList()
        } catch (error: SecurityException) {
            lastError = "Sem permissão para listar dispositivos MIDI."
            emptyList()
        } catch (error: RuntimeException) {
            lastError = "Falha ao listar dispositivos MIDI: ${error.message}"
            emptyList()
        }
        val currentIds = infos.map { it.id }.toSet()
        val stale = opened.keys.filter { it !in currentIds }
        for (id in stale) {
            closeDevice(id)
        }
        pending.retainAll(currentIds)
        for (info in infos) {
            if (info.id !in opened && info.id !in pending) {
                openDevice(info, manager)
            }
        }
        emitState()
    }

    private fun openDevice(info: MidiDeviceInfo, manager: MidiManager) {
        pending += info.id
        try {
            manager.openDevice(info, { device ->
                queueDeviceOpened(info, device)
            }, handler)
        } catch (error: SecurityException) {
            pending -= info.id
            lastError = "Permissão negada ao abrir ${deviceName(info)}: ${error.message}"
            emitState()
        } catch (error: RuntimeException) {
            pending -= info.id
            lastError = "Falha ao abrir ${deviceName(info)}: ${error.message}"
            emitState()
        }
    }

    private fun deviceName(info: MidiDeviceInfo): String {
        val properties = try {
            info.properties
        } catch (_: RuntimeException) {
            null
        }
        val name = properties?.getString(MidiDeviceInfo.PROPERTY_NAME)
            ?.takeIf { it.isNotBlank() }
            ?: properties?.getString(MidiDeviceInfo.PROPERTY_PRODUCT)
                ?.takeIf { it.isNotBlank() }
        return name ?: "MIDI ${info.id}"
    }

    private fun queueDeviceOpened(info: MidiDeviceInfo, device: MidiDevice?) {
        handler.post {
            pending -= info.id
            if (!started) {
                try {
                    device?.close()
                } catch (_: RuntimeException) {
                }
                return@post
            }
            if (device == null) {
                lastError = "Não foi possível abrir o dispositivo MIDI ${deviceName(info)}."
                emitState()
                return@post
            }
            val name = deviceName(info)
            val status = MidiDeviceStatus(
                id = info.id,
                name = name,
                kind = deviceKind(info),
            )
            val handle = engineHandle
            val result = if (handle != 0L) {
                try {
                    nativeApi.attachMidiDevice(handle, info.id, device, name)
                } catch (error: Throwable) {
                    lastError = "AMidi indisponível: ${error.message}"
                    -1
                }
            } else {
                lastError = "Motor de áudio ainda não criado."
                -1
            }
            if (result == 0) {
                opened[info.id] = OpenDevice(info, device, status)
                lastError = null
            } else {
                lastError = "Falha ao anexar dispositivo MIDI via AMidi (código $result)."
                try {
                    device.close()
                } catch (_: RuntimeException) {
                }
            }
            emitState()
        }
    }

    private fun closeDevice(deviceId: Int) {
        val entry = opened.remove(deviceId) ?: return
        val handle = engineHandle
        if (handle != 0L) {
            try {
                nativeApi.detachMidiDevice(handle, deviceId)
            } catch (_: Throwable) {
            }
        }
        try {
            entry.device.close()
        } catch (_: RuntimeException) {
        }
    }

    private fun deviceKind(info: MidiDeviceInfo): String = when (info.type) {
        MidiDeviceInfo.TYPE_USB -> "USB"
        MidiDeviceInfo.TYPE_VIRTUAL -> "Virtual"
        MidiDeviceInfo.TYPE_BLUETOOTH -> "BLE"
        else -> "MIDI"
    }

    private fun emitState() {
        val currentListener = listener ?: return
        val devices = opened.values
            .map { it.status }
            .sortedBy { it.name }
        val state = MidiConnectionState(
            permissionGranted = permissionGranted,
            active = started,
            devices = devices,
            nativeDeviceCount = devices.size,
            error = lastError,
        )
        currentListener(state)
    }
}
