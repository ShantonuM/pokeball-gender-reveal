package com.karemshantonu.genderreveal

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothSocket
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.os.CountDownTimer
import android.util.Log
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import com.karemshantonu.genderreveal.databinding.ActivityMainBinding
import java.io.IOException
import java.io.OutputStream
import java.util.UUID


/*******************************************************************************
 * MainActivity
 *
 * Connects to the Pokéball ESP32 over Bluetooth Serial Port Profile (SPP) on
 * startup and presents two buttons - Girl (pink) and Boy (blue).
 *
 * Flow:
 *   1. User taps Girl or Boy.
 *   2. A confirmation dialog appears.
 *   3. On confirm, 'g' or 'b' is spammed over BT every SPAM_INTERVAL_MS.
 *   4. The Pokéball latches the value and disconnects the BT link.
 *   5. The app detects the disconnect and shows "Gender data sent" dialog.
 *   6. CARD_REVEAL_DELAY_MS after confirmation, CardRevealActivity launches
 *      showing a Pokemon-style card matching the chosen gender.
 *
 * The target device must already be paired in Android's Bluetooth settings
 * before launching the app.
 ******************************************************************************/
class MainActivity : AppCompatActivity()
{
    /***************************************************************************
     * Data
     **************************************************************************/

    /* Standard SPP UUID - same on all devices */
    private val SPP_UUID = UUID.fromString("00001101-0000-1000-8000-00805F9B34FB")

    /* MAC address of the Pokéball ESP32 */
    // private val POKEBALL_MAC = "B0:CB:D8:E9:77:46"
    private val POKEBALL_MAC = "70:4B:CA:27:B8:E2"

    /* Interval between each spammed byte, in ms */
    private val SPAM_INTERVAL_MS = 10L

    /*
     * How long after the user confirms a gender before the card reveal screen
     * launches. Set to 40 seconds to match the Pokéball countdown + open time.
     */
    private val CARD_REVEAL_DELAY_MS = 10_000L

    private val TAG = "GenderReveal"

    /* Bluetooth */
    private var btAdapter:     BluetoothAdapter? = null
    private var btSocket:      BluetoothSocket?  = null
    private var btOutput:      OutputStream?     = null

    /* Background threads */
    private var connectThread: Thread? = null
    private var spamThread:    Thread? = null

    /*
     * Latched once the user confirms a selection. Prevents the buttons from
     * being pressed again after a gender has been sent.
     */
    private var genderSent:  Boolean = false
    private var genderChosen: Char   = 0.toChar()

    /* Timer that fires CardRevealActivity 40 s after confirmation */
    private var cardRevealTimer: CountDownTimer? = null

    /* View binding */
    private lateinit var binding: ActivityMainBinding

    /* Permissions required at runtime */
    private val BT_PERMISSIONS = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S)
        arrayOf(
            Manifest.permission.BLUETOOTH_CONNECT,
            Manifest.permission.BLUETOOTH_SCAN
        )
    else
        arrayOf(
            Manifest.permission.BLUETOOTH,
            Manifest.permission.BLUETOOTH_ADMIN,
            Manifest.permission.ACCESS_FINE_LOCATION
        )

    private val PERMISSION_REQUEST_CODE = 1


    /***************************************************************************
     * Lifecycle
     **************************************************************************/

    override fun onCreate(savedInstanceState: Bundle?)
    {
        super.onCreate(savedInstanceState)

        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        val btManager = getSystemService(BLUETOOTH_SERVICE) as BluetoothManager
        btAdapter = btManager.adapter

        if (btAdapter == null)
        {
            showToast("This device does not support Bluetooth")
            return
        }

        if (!hasBluetoothPermissions())
        {
            requestBluetoothPermissions()
        }
        else
        {
            connectToPokeball()
        }

        setupButtons()
    }

    override fun onDestroy()
    {
        super.onDestroy()
        cardRevealTimer?.cancel()
        stopSpam()
        disconnectBt()
    }


    /***************************************************************************
     * Permissions
     **************************************************************************/

    private fun hasBluetoothPermissions(): Boolean
    {
        return BT_PERMISSIONS.all {
            ContextCompat.checkSelfPermission(this, it) == PackageManager.PERMISSION_GRANTED
        }
    }

    private fun requestBluetoothPermissions()
    {
        ActivityCompat.requestPermissions(this, BT_PERMISSIONS, PERMISSION_REQUEST_CODE)
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)

        if (requestCode == PERMISSION_REQUEST_CODE)
        {
            if (grantResults.all { it == PackageManager.PERMISSION_GRANTED })
            {
                connectToPokeball()
            }
            else
            {
                showToast("Bluetooth permissions are required to use this app")
                setStatus("Permission denied")
            }
        }
    }


    /***************************************************************************
     * Bluetooth connection
     **************************************************************************/

    /*
     * Spawns a background thread that opens an RFCOMM socket to the Pokéball
     * and connects. Updates the status label on the UI thread when done.
     */
    private fun connectToPokeball()
    {
        setStatus("Connecting...")
        setButtonsEnabled(false)

        connectThread = Thread {
            try
            {
                val device: BluetoothDevice? = btAdapter?.getRemoteDevice(POKEBALL_MAC)

                if (device == null)
                {
                    runOnUiThread {
                        setStatus("Device not found - is it paired?")
                        showToast("Could not find $POKEBALL_MAC. Pair it in Bluetooth settings first.")
                    }
                    return@Thread
                }

                /* Cancel discovery - it slows down the connection */
                if (hasBluetoothPermissions())
                {
                    btAdapter?.cancelDiscovery()
                }

                val socket = device.createRfcommSocketToServiceRecord(SPP_UUID)
                socket.connect()

                btSocket = socket
                btOutput = socket.outputStream

                Log.d(TAG, "Connected to Pokéball")

                runOnUiThread {
                    setStatus("Connected to Pokéball")
                    setButtonsEnabled(true)
                }
            }
            catch (e: SecurityException)
            {
                Log.e(TAG, "Security exception during connect: ${e.message}")
                runOnUiThread {
                    setStatus("Permission error")
                    showToast("Bluetooth permission error: ${e.message}")
                }
            }
            catch (e: IOException)
            {
                Log.e(TAG, "IOException during connect: ${e.message}")
                runOnUiThread {
                    setStatus("Connection failed - is the Pokéball on?")
                    showToast("Could not connect. Make sure the Pokéball is powered on and paired.")
                }
            }
        }

        connectThread?.start()
    }

    /* Close the socket and release the output stream */
    private fun disconnectBt()
    {
        try
        {
            btOutput?.close()
            btSocket?.close()
        }
        catch (e: IOException)
        {
            Log.e(TAG, "Error closing BT socket: ${e.message}")
        }

        btOutput = null
        btSocket = null
    }


    /***************************************************************************
     * Button setup
     **************************************************************************/

    /*
     * Each button shows a confirmation dialog on click.
     * No hold required - the spam runs automatically after confirmation.
     */
    private fun setupButtons()
    {
        binding.btnGirl.setOnClickListener {
            if (!genderSent)
            {
                showConfirmationDialog("Girl", 'g')
            }
        }

        binding.btnBoy.setOnClickListener {
            if (!genderSent)
            {
                showConfirmationDialog("Boy", 'b')
            }
        }
    }

    /*
     * Show a confirmation dialog before committing the gender selection.
     * On confirm: start spamming the byte, start the 40 s card reveal timer.
     * On cancel: do nothing.
     */
    private fun showConfirmationDialog(label: String, byte: Char)
    {
        AlertDialog.Builder(this)
            .setTitle("Confirm selection")
            .setMessage("Send \"$label\" to the Pokéball?")
            .setPositiveButton("Yes, send it") { dialog, _ ->
                dialog.dismiss()
                onGenderConfirmed(byte)
            }
            .setNegativeButton("Cancel") { dialog, _ ->
                dialog.dismiss()
            }
            .setCancelable(false)
            .show()
    }

    /*
     * Called after the user confirms their gender selection.
     * Disables both buttons, starts the spam loop, and starts the card reveal
     * countdown timer.
     */
    private fun onGenderConfirmed(byte: Char)
    {
        genderSent   = true
        genderChosen = byte

        setButtonsEnabled(false)
        setStatus("Sending to Pokéball...")

        startSpam(byte)
        startCardRevealTimer(byte)
    }

    /*
     * Start a background thread that repeatedly sends the given byte over BT
     * every SPAM_INTERVAL_MS. Runs until the Pokéball closes the connection,
     * which is detected via an IOException on write.
     */
    private fun startSpam(byte: Char)
    {
        stopSpam()

        val out = btOutput ?: run {
            showToast("Not connected to Pokéball")
            return
        }

        spamThread = Thread {
            try
            {
                while (!Thread.currentThread().isInterrupted)
                {
                    out.write(byte.code)
                    out.flush()
                    Thread.sleep(SPAM_INTERVAL_MS)
                }
            }
            catch (e: IOException)
            {
                /*
                 * The Pokéball closed the connection after latching the gender
                 * value. Clean up and notify the user.
                 */
                Log.d(TAG, "Pokéball disconnected after latching gender - expected")

                stopSpam()
                disconnectBt()

                runOnUiThread {
                    setStatus("Gender data sent - card reveals in ~${CARD_REVEAL_DELAY_MS / 1000}s")
                    showDataSentDialog()
                }
            }
            catch (e: InterruptedException)
            {
                /* Normal exit via stopSpam() - no action needed */
            }
        }

        spamThread?.start()
    }

    /* Interrupt the spam thread */
    private fun stopSpam()
    {
        spamThread?.interrupt()
        spamThread = null
    }

    /*
     * Starts a CountDownTimer that launches CardRevealActivity after
     * CARD_REVEAL_DELAY_MS. Updates the status label with a live countdown
     * so the user knows how long until the card appears.
     */
    private fun startCardRevealTimer(gender: Char)
    {
        cardRevealTimer?.cancel()

        cardRevealTimer = object : CountDownTimer(CARD_REVEAL_DELAY_MS, 1000)
        {
            override fun onTick(millisUntilFinished: Long)
            {
                val secondsLeft = millisUntilFinished / 1000
                runOnUiThread {
                    setStatus("Card reveals in ${secondsLeft}s...")
                }
            }

            override fun onFinish()
            {
                runOnUiThread {
                    launchCardReveal(gender)
                }
            }
        }.start()
    }

    /* Launch the full-screen Pokemon card reveal activity */
    private fun launchCardReveal(gender: Char)
    {
        val intent = Intent(this, CardRevealActivity::class.java)
        intent.putExtra(CardRevealActivity.EXTRA_GENDER, gender)
        startActivity(intent)
    }


    /***************************************************************************
     * UI helpers
     **************************************************************************/

    /*
     * Shown after the Pokéball disconnects to confirm the data was received.
     */
    private fun showDataSentDialog()
    {
        AlertDialog.Builder(this)
            .setTitle("Done!")
            .setMessage("Gender data sent to Pokéball.")
            .setPositiveButton("OK") { dialog, _ ->
                dialog.dismiss()
            }
            .setCancelable(false)
            .show()
    }

    private fun setStatus(message: String)
    {
        binding.tvStatus.text = message
    }

    private fun setButtonsEnabled(enabled: Boolean)
    {
        binding.btnGirl.isEnabled = enabled
        binding.btnBoy.isEnabled  = enabled
        binding.btnGirl.alpha = if (enabled) 1.0f else 0.4f
        binding.btnBoy.alpha  = if (enabled) 1.0f else 0.4f
    }

    private fun showToast(message: String)
    {
        Toast.makeText(this, message, Toast.LENGTH_LONG).show()
    }
}
