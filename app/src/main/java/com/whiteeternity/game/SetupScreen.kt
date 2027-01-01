package com.whiteeternity.game

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

@Suppress("ktlint:standard:function-naming")
@Composable
fun SetupScreen(
    status: AssetMountStatus,
    onRecheck: () -> Unit,
    onContinueAnyway: () -> Unit,
) {
    var showExternalHint by remember { mutableStateOf(false) }

    val bgColor = Color(0xFF0B1320)
    val cardColor = Color(0xFF142136)
    val accentColor = Color(0xFF66B3FF)
    val okColor = Color(0xFF6CE59A)
    val missColor = Color(0xFFFF7A7A)

    Column(
        modifier =
            Modifier
                .fillMaxSize()
                .background(bgColor)
                .padding(horizontal = 32.dp, vertical = 24.dp),
        verticalArrangement = Arrangement.Center,
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            text = "星辰恋曲的白色永恒 FHD",
            color = Color.White,
            fontSize = 24.sp,
            fontWeight = FontWeight.Bold,
        )
        Spacer(modifier = Modifier.height(6.dp))
        Text(
            text = "首次启动需要安装配套资源包（后续更新仅需覆盖安装主程序）",
            color = Color(0xFFB7C7DC),
            fontSize = 14.sp,
        )
        Spacer(modifier = Modifier.height(20.dp))

        Card(
            modifier = Modifier.fillMaxWidth(0.85f),
            shape = RoundedCornerShape(14.dp),
            colors = CardDefaults.cardColors(containerColor = cardColor),
        ) {
            Column(
                modifier = Modifier.padding(18.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                PackStatusRow(
                    title = "图像与视频资源包 (com.whiteeternity.assets.graphics)",
                    ready = status.graphicsReady,
                    detail =
                        when {
                            status.graphicsApkInstalled -> "已安装配套 APK"
                            status.externalGraphicsReady -> "已从本地目录挂载"
                            else -> "未安装 — 请安装 Assets-Graphics APK"
                        },
                    okColor = okColor,
                    missColor = missColor,
                )
                PackStatusRow(
                    title = "音频与语音资源包 (com.whiteeternity.assets.audio)",
                    ready = status.audioReady,
                    detail =
                        when {
                            status.audioApkInstalled -> "已安装配套 APK"
                            status.externalAudioReady -> "已从本地目录挂载"
                            else -> "未安装 — 请安装 Assets-Audio APK"
                        },
                    okColor = okColor,
                    missColor = missColor,
                )
                if (showExternalHint) {
                    Text(
                        text = "本地目录备选路径：${status.externalPaksPath}",
                        color = Color(0xFF9AB4D4),
                        fontSize = 12.sp,
                    )
                }
            }
        }

        Spacer(modifier = Modifier.height(20.dp))

        Row(
            horizontalArrangement = Arrangement.spacedBy(14.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Button(
                onClick = onRecheck,
                colors = ButtonDefaults.buttonColors(containerColor = accentColor),
            ) {
                Text(text = "重新检测", color = Color(0xFF06101E), fontWeight = FontWeight.SemiBold)
            }
            OutlinedButton(onClick = { showExternalHint = !showExternalHint }) {
                Text(text = "本地目录说明", color = Color(0xFFD6E6F9))
            }
            if (status.allRequiredReady) {
                Button(onClick = onContinueAnyway) {
                    Text(text = "进入游戏")
                }
            }
        }
    }
}

@Suppress("ktlint:standard:function-naming")
@Composable
private fun PackStatusRow(
    title: String,
    ready: Boolean,
    detail: String,
    okColor: Color,
    missColor: Color,
) {
    Column(modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = title,
                color = Color.White,
                style = MaterialTheme.typography.bodyMedium,
                fontWeight = FontWeight.Medium,
            )
            Text(
                text = if (ready) "就绪" else "缺失",
                color = if (ready) okColor else missColor,
                fontWeight = FontWeight.Bold,
                fontSize = 14.sp,
            )
        }
        Text(
            text = detail,
            color = Color(0xFFA2B5CE),
            fontSize = 12.sp,
        )
    }
}
