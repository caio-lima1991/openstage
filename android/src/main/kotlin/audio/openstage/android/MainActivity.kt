// SPDX-License-Identifier: GPL-3.0-or-later

package audio.openstage.android

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.core.content.ContextCompat
import audio.openstage.android.ui.OpenStageTheme
import audio.openstage.android.ui.StageScreen

class MainActivity : ComponentActivity() {
    private val viewModel: StageViewModel by viewModels {
        StageViewModel.factory(application)
    }

    private val midiPermissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestPermission(),
    ) { granted ->
        viewModel.onMidiPermissionResult(granted)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            OpenStageTheme {
                StageScreen(viewModel = viewModel)
            }
        }
    }

    override fun onResume() {
        super.onResume()
        requestMidiPermissionIfNeeded()
        viewModel.onAudioStart()
    }

    override fun onPause() {
        viewModel.onAudioStop()
        super.onPause()
    }

    private fun requestMidiPermissionIfNeeded() {
        val permission = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            Manifest.permission.BLUETOOTH_CONNECT
        } else {
            Manifest.permission.BLUETOOTH
        }
        val granted = ContextCompat.checkSelfPermission(this, permission) ==
            PackageManager.PERMISSION_GRANTED
        if (granted) {
            viewModel.onMidiPermissionResult(true)
        } else {
            midiPermissionLauncher.launch(permission)
        }
    }
}
