package dev.cclash.android.ui

import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.text.Editable
import android.text.TextUtils
import android.text.TextWatcher
import android.view.Gravity
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.EditText
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import com.google.android.material.bottomsheet.BottomSheetBehavior
import com.google.android.material.bottomsheet.BottomSheetDialog
import com.google.android.material.bottomsheet.BottomSheetDialogFragment
import com.google.android.material.button.MaterialButton
import com.google.android.material.materialswitch.MaterialSwitch
import com.google.android.material.tabs.TabLayout
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray

internal class FluentColors(dark: Boolean, customAccent: Int = 0) {
    val card = Color.parseColor(if (dark) "#1A1E27" else "#FFFFFF")
    val canvas = Color.parseColor(if (dark) "#14171E" else "#FAFBFD")
    val text = Color.parseColor(if (dark) "#F1F3F7" else "#181A1F")
    val secondary = Color.parseColor(if (dark) "#9AA1B0" else "#5A606D")
    val accent = if (customAccent != 0) customAccent or Color.BLACK
        else Color.parseColor(if (dark) "#3B82F6" else "#2563EB")
    val onAccent = if (customAccent in setOf(0x06B6D4, 0x10B981, 0xF59E0B)) 0xFF111318.toInt() else Color.WHITE
    val inactive = Color.parseColor(if (dark) "#3A4252" else "#CBD5E1")
    fun checkedColors(off: Int) = ColorStateList(
        arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()), intArrayOf(accent, off)
    )

    fun styleInput(input: EditText) {
        input.setTextColor(text)
        input.setHintTextColor(secondary)
        input.backgroundTintList = ColorStateList.valueOf(accent)
        input.highlightColor = (accent and 0x00FFFFFF) or 0x40000000
    }

    fun styleButton(button: MaterialButton) {
        button.backgroundTintList = ColorStateList.valueOf(accent)
        button.setTextColor(onAccent)
    }
}

class PerAppPickerSheet : BottomSheetDialogFragment() {
    data class AppItem(
        val label: String,
        val packageName: String,
        val icon: Drawable?,
        val isSystem: Boolean
    )

    private lateinit var colors: FluentColors
    private var applyColors: (() -> Unit)? = null

    internal fun updateTheme(isDark: Boolean, accent: Int) {
        arguments?.putBoolean(ARG_DARK, isDark)
        arguments?.putInt(ARG_ACCENT, accent)
        colors = FluentColors(isDark, accent)
        applyColors?.invoke()
    }

    private var currentMode: Int = 2 // 0=Global, 1=Whitelist, 2=Blacklist
    private var showSystemApps: Boolean = false
    private var searchQuery: String = ""
    private val selectedPackages = linkedSetOf<String>()
    private var allApps: List<AppItem> = emptyList()
    private lateinit var adapter: AppListAdapter
    private lateinit var summaryView: TextView
    private var refreshPresets: (() -> Unit)? = null

    private data class QuickPreset(
        val label: String,
        val packagePrefixes: List<String>
    )

    companion object {
        const val ARG_MODE = "mode"
        const val ARG_PKGS_JSON = "pkgs_json"

        const val RESULT = "per_app_picker"
        private const val ARG_DARK = "dark"
        private const val ARG_ACCENT = "accent"

        // Bank + Remote Control direct preset (ART-AND-04)
        private val BANK_REMOTE_PREFIXES = listOf(
            // Remote control
            "com.netease.uuremote",
            "com.netease.uu.remote",
            "com.netease.gameviewer",
            "youqu.android.todesk",
            "com.oray.sunlogin",
            "com.teamviewer.teamviewer.market.mobile",
            "com.teamviewer.host.market",
            "com.anydesk.anydeskandroid",
            "com.carriez.flutter_hbb",
            "com.rustdesk.rustdesk",
            // Common Chinese banks & payment
            "cmb.pb",
            "com.cmbchina.pb",
            "com.icbc",
            "com.chinamworld.main",
            "com.android.bankabc",
            "com.chinamworld.bocmbci",
            "com.bankcomm.Bankcomm",
            "com.yitong.mbank.psbc",
            "com.unionpay",
            "com.pingan.paces.ccms",
            "com.ecitic.bank.mobile",
            "com.cebbank.mobile.cemb",
            "com.cib.cibmb",
            "com.spdbccc.app",
            "cn.com.spdb.mobilebank.per",
            "cn.com.cmbc.newmbank",
            "com.eg.android.AlipayGphone"
        )

        private val QUICK_PRESETS = listOf(
            QuickPreset(
                "微信/QQ",
                listOf("com.tencent.mm", "com.tencent.mobileqq", "com.tencent.tim", "com.tencent.wework")
            ),
            QuickPreset(
                "地图导航",
                listOf("com.autonavi.minimap", "com.baidu.BaiduMap", "com.tencent.map")
            ),
            QuickPreset(
                "国内影音",
                listOf(
                    "tv.danmaku.bili",
                    "com.netease.cloudmusic",
                    "com.tencent.qqmusic",
                    "com.ss.android.ugc.aweme",
                    "com.qiyi.video",
                    "com.tencent.qqlive",
                    "com.youku.phone",
                    "com.hunantv.imgo.activity",
                    "com.xingin.xhs"
                )
            )
        )

        fun newInstance(mode: Int, packagesJson: String, isDark: Boolean, accent: Int = 0): PerAppPickerSheet {
            return PerAppPickerSheet().apply {
                arguments = Bundle().apply {
                    putBoolean(ARG_DARK, isDark)
                    putInt(ARG_ACCENT, accent)
                    putInt(ARG_MODE, mode)
                    putString(ARG_PKGS_JSON, packagesJson)
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        colors = FluentColors(requireArguments().getBoolean(ARG_DARK), requireArguments().getInt(ARG_ACCENT))
        val state = savedInstanceState ?: requireArguments()
        currentMode = state.getInt(ARG_MODE, 2)
        showSystemApps = state.getBoolean("showSystem")
        searchQuery = state.getString("query").orEmpty()
        val raw = state.getString(ARG_PKGS_JSON).orEmpty()
        runCatching {
            val arr = JSONArray(raw)
            for (i in 0 until arr.length()) {
                val p = arr.optString(i)
                if (p.isNotEmpty()) selectedPackages.add(p)
            }
        }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putInt(ARG_MODE, currentMode)
        outState.putString(ARG_PKGS_JSON, JSONArray(selectedPackages.toList()).toString())
        outState.putBoolean("showSystem", showSystemApps)
        outState.putString("query", searchQuery)
    }

    override fun onDestroyView() {
        applyColors = null
        refreshPresets = null
        super.onDestroyView()
    }

    override fun onStart() {
        super.onStart()
        val sheet = (dialog as? BottomSheetDialog)?.findViewById<View>(com.google.android.material.R.id.design_bottom_sheet)
        if (sheet != null) {
            sheet.setBackgroundColor(colors.card)
            sheet.layoutParams.height = (resources.displayMetrics.heightPixels * 0.88f).toInt()
            BottomSheetBehavior.from(sheet).state = BottomSheetBehavior.STATE_EXPANDED
        }
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        val ctx = requireContext()
        val dp = resources.displayMetrics.density
        fun px(v: Int) = (v * dp).toInt()

        val root = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(16), px(12), px(16), px(16))
        }

        val headerRow = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val title = TextView(ctx).apply {
            text = "分应用代理"
            textSize = 17f
            setTypeface(typeface, Typeface.BOLD)
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val saveBtn = MaterialButton(ctx).apply {
            text = "保存"
            setOnClickListener {
                val arr = JSONArray()
                selectedPackages.forEach { arr.put(it) }
                parentFragmentManager.setFragmentResult(RESULT, Bundle().apply {
                    putInt(ARG_MODE, currentMode)
                    putString(ARG_PKGS_JSON, arr.toString())
                })
                dismiss()
            }
        }
        headerRow.addView(title)
        headerRow.addView(saveBtn)
        root.addView(headerRow)

        summaryView = TextView(ctx).apply {
            textSize = 12f
            setPadding(0, px(4), 0, px(6))
        }
        root.addView(summaryView)

        val tabs = TabLayout(ctx).apply {
            addTab(newTab().setText("全部代理"))
            addTab(newTab().setText("仅代理所选"))
            addTab(newTab().setText("所选应用直连"))
            getTabAt(currentMode.coerceIn(0, 2))?.select()
            addOnTabSelectedListener(object : TabLayout.OnTabSelectedListener {
                override fun onTabSelected(tab: TabLayout.Tab?) {
                    currentMode = tab?.position ?: 0
                    updateSummary()
                    refreshPresets?.invoke()
                }
                override fun onTabUnselected(tab: TabLayout.Tab?) {}
                override fun onTabReselected(tab: TabLayout.Tab?) {}
            })
        }
        root.addView(tabs)

        // Prominent Bank & Remote Control Direct toggle card (ART-AND-04)
        val bankRemoteCard = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(14), px(10), px(12), px(10))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = px(10)
            }
        }
        val bankRemoteLabel = TextView(ctx).apply {
            text = "银行、远控应用直连"
            textSize = 14f
            setTypeface(typeface, Typeface.BOLD)
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val bankRemoteSwitch = MaterialSwitch(ctx)
        bankRemoteCard.addView(bankRemoteLabel)
        bankRemoteCard.addView(bankRemoteSwitch)
        root.addView(bankRemoteCard)

        // Secondary quick preset chips
        val presetScroll = HorizontalScrollView(ctx).apply {
            isHorizontalScrollBarEnabled = false
            setPadding(0, px(8), 0, px(2))
        }
        val presetRow = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val presetChipViews = mutableListOf<Pair<QuickPreset, TextView>>()

        fun matchedInstalled(prefixes: List<String>): List<String> {
            return allApps.map { it.packageName }.filter { pkg ->
                prefixes.any { pfx -> pkg == pfx || pkg.startsWith("$pfx.") }
            }
        }

        var updatingBankSwitch = false
        fun syncPresetControls() {
            val palette = colors
            val cardBg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = px(12).toFloat()
                setColor(palette.canvas)
                setStroke(px(1), palette.inactive)
            }
            bankRemoteCard.background = cardBg
            bankRemoteLabel.setTextColor(palette.text)
            bankRemoteSwitch.thumbTintList = ColorStateList.valueOf(Color.WHITE)
            bankRemoteSwitch.trackTintList = palette.checkedColors(palette.inactive)

            val matchedBank = matchedInstalled(BANK_REMOTE_PREFIXES)
            val bankActive = currentMode == 2 && matchedBank.isNotEmpty() &&
                matchedBank.all { selectedPackages.contains(it) }
            updatingBankSwitch = true
            bankRemoteSwitch.isChecked = bankActive
            updatingBankSwitch = false

            val softAccent = (palette.accent and 0x00FFFFFF) or 0x22000000
            for ((preset, chip) in presetChipViews) {
                val matched = matchedInstalled(preset.packagePrefixes)
                val active = matched.isNotEmpty() && matched.all { selectedPackages.contains(it) }
                val bg = GradientDrawable().apply {
                    shape = GradientDrawable.RECTANGLE
                    cornerRadius = px(14).toFloat()
                    setColor(if (active) softAccent else palette.canvas)
                    setStroke(px(1), if (active) palette.accent else palette.inactive)
                }
                chip.background = bg
                chip.setTextColor(if (active) palette.accent else palette.secondary)
                chip.setTypeface(Typeface.DEFAULT, if (active) Typeface.BOLD else Typeface.NORMAL)
            }
        }
        refreshPresets = { syncPresetControls() }

        fun toggleBankRemote(enable: Boolean) {
            val matched = matchedInstalled(BANK_REMOTE_PREFIXES)
            if (enable) {
                if (matched.isEmpty()) {
                    Toast.makeText(ctx, "未检测到已安装的银行或远控应用", Toast.LENGTH_SHORT).show()
                    syncPresetControls()
                    return
                }
                if (currentMode != 2) {
                    currentMode = 2
                    tabs.getTabAt(2)?.select()
                }
                selectedPackages.addAll(matched)
            } else {
                selectedPackages.removeAll(matched.toSet())
            }
            updateSummary()
            syncPresetControls()
            adapter.notifyDataSetChanged()
        }

        bankRemoteSwitch.setOnCheckedChangeListener { _, checked ->
            if (!updatingBankSwitch) toggleBankRemote(checked)
        }
        bankRemoteCard.setOnClickListener {
            bankRemoteSwitch.isChecked = !bankRemoteSwitch.isChecked
        }

        for ((idx, preset) in QUICK_PRESETS.withIndex()) {
            val chip = TextView(ctx).apply {
                text = preset.label
                textSize = 11.5f
                setPadding(px(11), px(6), px(11), px(6))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    if (idx > 0) marginStart = px(6)
                }
                setOnClickListener {
                    val matched = matchedInstalled(preset.packagePrefixes)
                    if (matched.isEmpty()) {
                        Toast.makeText(ctx, "未检测到已安装的${preset.label}应用", Toast.LENGTH_SHORT).show()
                        return@setOnClickListener
                    }
                    val allSelected = matched.all { selectedPackages.contains(it) }
                    if (allSelected) {
                        selectedPackages.removeAll(matched.toSet())
                    } else {
                        selectedPackages.addAll(matched)
                    }
                    updateSummary()
                    syncPresetControls()
                    adapter.notifyDataSetChanged()
                }
            }
            presetChipViews.add(preset to chip)
            presetRow.addView(chip)
        }
        presetScroll.addView(presetRow)
        root.addView(presetScroll)

        val filterRow = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, px(8), 0, px(8))
        }
        val searchInput = EditText(ctx).apply {
            setText(searchQuery)
            hint = "搜索应用"
            textSize = 13f
            isSingleLine = true
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: Editable?) {
                    searchQuery = s?.toString().orEmpty().trim().lowercase()
                    applyFilter()
                }
            })
        }
        val sysSwitch = MaterialSwitch(ctx).apply {
            textSize = 12f
            text = "系统应用"
            isChecked = showSystemApps
            setOnCheckedChangeListener { _, checked ->
                showSystemApps = checked
                applyFilter()
            }
        }
        filterRow.addView(searchInput)
        filterRow.addView(sysSwitch)
        root.addView(filterRow)

        adapter = AppListAdapter(selectedPackages, colors) { pkg, checked ->
            if (checked) selectedPackages.add(pkg) else selectedPackages.remove(pkg)
            updateSummary()
            refreshPresets?.invoke()
        }
        val recycler = RecyclerView(ctx).apply {
            layoutManager = LinearLayoutManager(ctx)
            this.adapter = this@PerAppPickerSheet.adapter
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f
            )
        }
        root.addView(recycler)

        applyColors = {
            root.setBackgroundColor(colors.card)
            dialog?.findViewById<View>(com.google.android.material.R.id.design_bottom_sheet)
                ?.setBackgroundColor(colors.card)
            title.setTextColor(colors.text)
            colors.styleButton(saveBtn)
            summaryView.setTextColor(colors.secondary)
            tabs.setBackgroundColor(colors.canvas)
            tabs.setTabTextColors(colors.secondary, colors.accent)
            tabs.setSelectedTabIndicatorColor(colors.accent)
            tabs.tabRippleColor = ColorStateList.valueOf((colors.accent and 0x00FFFFFF) or 0x24000000)
            colors.styleInput(searchInput)
            sysSwitch.setTextColor(colors.text)
            sysSwitch.thumbTintList = ColorStateList.valueOf(Color.WHITE)
            sysSwitch.trackTintList = colors.checkedColors(colors.inactive)
            recycler.setBackgroundColor(colors.canvas)
            adapter.colors = colors
            adapter.notifyDataSetChanged()
            syncPresetControls()
        }
        applyColors?.invoke()
        updateSummary()
        return root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        loadInstalledApps()
    }

    private fun updateSummary() {
        val modeDesc = when (currentMode) {
            1 -> "仅代理所选"
            2 -> "所选直连"
            else -> "全部代理"
        }
        summaryView.text = "已选 ${selectedPackages.size} 个 · $modeDesc"
    }

    private fun loadInstalledApps() {
        val pm = requireContext().packageManager
        val selfPkg = requireContext().packageName
        val selected = selectedPackages.toSet()
        viewLifecycleOwner.lifecycleScope.launch {
            val loaded = withContext(Dispatchers.IO) {
                val apps = pm.getInstalledApplications(PackageManager.GET_META_DATA)
                apps.filter { it.packageName != selfPkg }
                    .map { info ->
                        val hasLauncher = pm.getLaunchIntentForPackage(info.packageName) != null
                        val isSys = ((info.flags and ApplicationInfo.FLAG_SYSTEM) != 0) && !hasLauncher
                        AppItem(
                            label = runCatching { pm.getApplicationLabel(info).toString() }.getOrDefault(info.packageName),
                            packageName = info.packageName,
                            icon = runCatching { pm.getApplicationIcon(info) }.getOrNull(),
                            isSystem = isSys
                        )
                    }
                    .sortedWith(
                        compareByDescending<AppItem> { selected.contains(it.packageName) }
                            .thenBy { it.label.lowercase() }
                    )
            }
            allApps = loaded
            applyFilter()
            refreshPresets?.invoke()
        }
    }

    private fun applyFilter() {
        val filtered = allApps.filter { item ->
            (showSystemApps || !item.isSystem || selectedPackages.contains(item.packageName)) &&
                (searchQuery.isEmpty() ||
                    item.label.lowercase().contains(searchQuery) ||
                    item.packageName.lowercase().contains(searchQuery))
        }
        adapter.submit(filtered)
    }

    private class AppListAdapter(
        private val selected: Set<String>,
        var colors: FluentColors,
        private val onToggle: (String, Boolean) -> Unit
    ) : RecyclerView.Adapter<AppListAdapter.AppItemViewHolder>() {
        private var items: List<AppItem> = emptyList()

        fun submit(next: List<AppItem>) {
            items = next
            notifyDataSetChanged()
        }

        class AppItemViewHolder(
            val row: LinearLayout,
            val icon: ImageView,
            val title: TextView,
            val pkg: TextView,
            val sw: MaterialSwitch
        ) : RecyclerView.ViewHolder(row)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): AppItemViewHolder {
            val ctx = parent.context
            val dp = ctx.resources.displayMetrics.density
            fun px(v: Int) = (v * dp).toInt()

            val row = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(px(4), px(8), px(4), px(8))
                layoutParams = RecyclerView.LayoutParams(
                    RecyclerView.LayoutParams.MATCH_PARENT,
                    RecyclerView.LayoutParams.WRAP_CONTENT
                )
            }
            val icon = ImageView(ctx).apply {
                layoutParams = LinearLayout.LayoutParams(px(36), px(36)).apply {
                    marginEnd = px(12)
                }
            }
            val textCol = LinearLayout(ctx).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            val title = TextView(ctx).apply {
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
                textSize = 14f
                setTypeface(typeface, Typeface.BOLD)
            }
            val pkg = TextView(ctx).apply {
                textSize = 11f
                typeface = Typeface.MONOSPACE
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.MIDDLE
            }
            textCol.addView(title)
            textCol.addView(pkg)
            val sw = MaterialSwitch(ctx)
            row.addView(icon)
            row.addView(textCol)
            row.addView(sw)
            return AppItemViewHolder(row, icon, title, pkg, sw)
        }

        override fun getItemCount(): Int = items.size

        override fun onBindViewHolder(holder: AppItemViewHolder, position: Int) {
            val item = items[position]
            holder.title.setTextColor(colors.text)
            holder.pkg.setTextColor(colors.secondary)
            holder.sw.thumbTintList = ColorStateList.valueOf(Color.WHITE)
            holder.sw.trackTintList = colors.checkedColors(colors.inactive)
            holder.title.text = item.label
            holder.pkg.text = item.packageName
            holder.icon.setImageDrawable(item.icon)
            holder.sw.setOnCheckedChangeListener(null)
            holder.sw.isChecked = selected.contains(item.packageName)
            holder.sw.setOnCheckedChangeListener { _, checked ->
                onToggle(item.packageName, checked)
            }
            holder.row.setOnClickListener {
                holder.sw.isChecked = !holder.sw.isChecked
            }
        }
    }
}
