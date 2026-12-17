package org.moonmodules.moonlight

import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.util.Log

/**
 * The platform's mDNS on Android: the program's calls (main_android.cpp, host_mdns.h) registered with NsdManager, Android's
 * own service discovery, so a browser, Home Assistant or another MoonLight sees the device under its name.
 *
 * Android keeps its own host name, so the services resolve to this device's address while `<name>.local` stays the system's.
 */
object Mdns {
    lateinit var nsd: NsdManager   // the service sets it before the program starts
    private var name = "MoonLight"
    private var begun = false   // between begin and end, when a service registers as it is announced
    private data class Service(val port: Int, val txt: String)   // txt: one `key=value` item, empty for none
    private val services = mutableMapOf<String, Service>()
    private val listeners = mutableMapOf<String, NsdManager.RegistrationListener>()
    @Volatile private var refused = ""   // what NsdManager refused since the last begin; NetworkModule reads it and starts mDNS again with backoff

    /** Announce the device's services under [deviceName]; a rename registers every service again under the new one. */
    @JvmStatic @Synchronized fun begin(deviceName: String) {
        name = deviceName
        begun = true
        refused = ""
        for ((type, service) in services.toMap()) register(type, service)
    }

    @JvmStatic @Synchronized fun advertise(type: String, proto: String, port: Int, txt: String) {
        val service = Service(port, txt)
        services["$type.$proto"] = service
        if (begun) register("$type.$proto", service)
    }

    @JvmStatic @Synchronized fun withdraw(type: String, proto: String) {
        services.remove("$type.$proto")
        unregister("$type.$proto")
    }

    /** What NsdManager refused since the last [begin], empty while it announces everything: the platform's mDNS error. */
    @JvmStatic fun error(): String = refused

    /** Withdraw every service from the network, remembering them, so the next [begin] announces them again, as a board does. */
    @JvmStatic @Synchronized fun end() {
        begun = false
        for (type in listeners.keys.toList()) unregister(type)
    }

    // Registration answers through the listener, after registerService returned, so a failure is reported from there.
    private fun register(type: String, service: Service) {
        unregister(type)
        val info = NsdServiceInfo().apply {
            serviceName = name; serviceType = type; port = service.port
            if (service.txt.contains('=')) setAttribute(service.txt.substringBefore('='), service.txt.substringAfter('='))
        }
        val listener = object : NsdManager.RegistrationListener {
            override fun onServiceRegistered(info: NsdServiceInfo) {}
            override fun onRegistrationFailed(info: NsdServiceInfo, error: Int) {
                refuse(type, this, error)
            }
            override fun onServiceUnregistered(info: NsdServiceInfo) {}
            override fun onUnregistrationFailed(info: NsdServiceInfo, error: Int) {}
        }
        listeners[type] = listener
        nsd.registerService(info, NsdManager.PROTOCOL_DNS_SD, listener)
    }

    /** Note a refused registration, unless a withdraw, an end or a newer registration replaced [failed] since; static like them, so it takes their lock. */
    @JvmStatic @Synchronized private fun refuse(type: String, failed: NsdManager.RegistrationListener, error: Int) {
        Log.w("MoonLight", "mdns: $type not registered, error $error")
        if (listeners[type] !== failed) return
        listeners.remove(type)   // a refused registration holds nothing to unregister
        refused = "NsdManager refused $type (error $error)"
    }

    private fun unregister(type: String) {
        listeners.remove(type)?.let { runCatching { nsd.unregisterService(it) } }   // a refused registration holds nothing, which unregisterService throws on
    }
}
