"""Small control window for local mode selection. No microphone on window open."""
import json
import os
from pathlib import Path
import subprocess
import sys
import gi

gi.require_version('Gtk','4.0')
gi.require_version('Gdk','4.0')
from gi.repository import Gtk, Gdk, GLib, Gio, Pango
import preferences as pref
import colors
import threading
import local_models as local
import resources
from storage import preview_available
import copy
import importlib.util

ROOT=Path(__file__).resolve().parent
STYLE=b"""
 .doubao .section { font-size: 14px; font-weight: 600; color: #eff4ff; }
.doubao .sub, .doubao .note { font-size: 13px; color: #b4bfd3; }
.doubao .action { font-size: 15px; color: #eff4ff; }
.doubao .heading { font-size: 15px; font-weight: 650; color: #eff4ff; }
.doubao .title { font-size: 23px; font-weight: 700; color: #eff4ff; }
.doubao .brand { font-size: 17px; font-weight: 700; color: #eff4ff; }
.doubao .ok { color: #9de1cf; font-size: 13px; }
.doubao .error { color: #ffc694; font-size: 13px; }
window.doubao, .doubao headerbar { background: #141923; color: #eff4ff; border: none; box-shadow: none; }
.doubao headerbar { min-height: 34px; }
.doubao .rail { background: #202736; border-radius: 15px; }
.doubao .nav { background: transparent; }
.doubao .nav row { padding: 12px 13px; margin: 2px 0; border-radius: 9px; color: #dae3f4; }
.doubao .nav row:hover { background: #303a50; }
.doubao .nav row:selected { color: #92e6d4; background: #344564; font-weight: 650; }
.doubao .nav row label { font-size: 15px; }
.doubao .card { background: #202736; border: 1px solid #303b50; border-radius: 14px; }
.doubao separator { background: #303b50; min-height: 1px; }
.doubao button.binding, .doubao dropdown>button, .doubao button.clear, .doubao button.mode {
  color: #d8e6fc; background: #303c55; border-radius: 8px; border: 1px solid #435272;
  padding: 6px 11px; min-height: 22px; box-shadow: none; }
.doubao button.mode { font-size: 14px; padding: 7px 8px; }
.doubao button.binding:hover, .doubao button.clear:hover, .doubao button.mode:hover { background: #3b5178; }
.doubao button.recording, .doubao button.mode.chosen { background: #345fb7; border-color: #a3c7ff; color: white; }
.doubao button.apply { color: white; font-weight: 650; background: #4368d9; border-radius: 9px; padding: 8px 22px; min-height: 20px; }
.doubao button.apply:hover { background: #587ae2; }
.doubao switch { min-width: 41px; min-height: 22px; }
.doubao switch:checked, .doubao scale highlight { background: #4266d7; }
.doubao textview, .doubao textview text, .doubao passwordentry, .doubao entry {
    background: #141b28; color: #f0f5ff; font-size: 15px; border-radius: 9px; }
.doubao entry, .doubao passwordentry { padding: 7px 12px; border: 1px solid #3b4762; }
.doubao entry:focus-within { border-color: #87a7ff; }
.doubao entry placeholder { color: #9ba9c3; }
.doubao .preview { background: #141923; border-radius: 13px; padding: 9px; border: 1px solid #303b50; }
.doubao .preview .candidate { padding: 4px 12px; color: #eff4ff; }
.doubao .preview .selected { color: white; background: #4266d7; border-radius: 8px; }
.doubao .preview .spelling { color: #92e6d4; padding: 4px 10px; font-weight: 600; }
"""
def box(horizontal=False,spacing=0):
    return Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL if horizontal else Gtk.Orientation.VERTICAL,
                   spacing=spacing)
def label(text,style,expand=False):
    l=Gtk.Label(label=text,xalign=0)
    l.add_css_class(style);l.set_hexpand(expand);return l
def margin(widget,top,right,bottom,left):
    widget.set_margin_top(top);widget.set_margin_end(right)
    widget.set_margin_bottom(bottom);widget.set_margin_start(left)

class Window:
    def __init__(self,app):
        w=Gtk.ApplicationWindow(application=app,title='豆包输入法设置')
        # A separate D-Bus settings application can start without closing
        # an older settings window that still has unsaved trial text.
        self.w=w
        w.add_css_class('doubao')
        w.set_default_size(872,738)
        w.set_resizable(True)
        header=Gtk.HeaderBar()
        header.set_title_widget(label('豆包输入法设置','section'))
        w.set_titlebar(header)
        layout=box(True,24);margin(layout,4,22,20,16);w.set_child(layout)
        rail=box(spacing=12);rail.add_css_class('rail');layout.append(rail)
        rail.set_size_request(184,-1)
        brand=box(True,9);margin(brand,17,12,5,15)
        icon=Gtk.Image.new_from_file(str(ROOT/'doubao-arch.svg'));icon.set_pixel_size(34)
        brand.append(icon);brand.append(label('豆包输入法','brand'));rail.append(brand)
        self.nav=Gtk.ListBox();self.nav.add_css_class('nav')
        self.nav.set_selection_mode(Gtk.SelectionMode.SINGLE)
        self.nav.set_vexpand(True);margin(self.nav,0,10,0,10);rail.append(self.nav)
        self.navrows={};self.captions={}
        bottom=box(spacing=7);margin(bottom,0,12,14,12);rail.append(bottom)
        self.badge=label('正在检查','ok')
        bottom.append(self.badge)
        self.buttons={}
        for key,name in [('doubao','豆包直连'),('fcitx5','Fcitx5 兜底')]:
            b=Gtk.Button(label=name);b.add_css_class('mode');b.set_hexpand(True)
            b.connect('clicked',self.choose,key);bottom.append(b);self.buttons[key]=b
        self.login=Gtk.CheckButton(label='登录时启用豆包')
        self.login.connect('toggled',self.change_login)
        self.login.set_sensitive(False)
        self.login_sync=False
        bottom.append(self.login)
        self.detail=label('正在读取桌面状态…','note')
        self.detail.set_wrap(True);self.detail.set_max_width_chars(14);bottom.append(self.detail)
        pane=box(spacing=13);pane.set_hexpand(True);layout.append(pane)
        self.heading=label('语音输入','title');margin(self.heading,9,0,0,0);pane.append(self.heading)
        self.prefs=pref.load();self.capture=None;self.pressed=None;self.inhibited=False
        self.keybuttons={};self.toggles={};self.groups={}
        self.tabs=Gtk.Stack();self.tabs.set_hhomogeneous(False);self.tabs.set_vhomogeneous(False)
        self.tabs.set_transition_type(Gtk.StackTransitionType.NONE)
        self.tabs.set_vexpand(True);pane.append(self.tabs)
        self.build_voice();self.build_pinyin();self.build_downloads()
        self.build_shortcuts();self.build_phrases();self.build_appearance()
        if not local.choices(self.prefs) and self.prefs['voice']!='seed':
            self.open_downloads()
        self.nav.connect('row-selected',self.navigate)
        self.tabs.connect('notify::visible-child',self.page_changed)
        self.page_changed()
        pane.append(Gtk.Separator())
        inputrow=box(True,8);draft=Gtk.Entry();draft.set_hexpand(True)
        draft.set_placeholder_text('试打拼音，或按语音快捷键试说')
        draft.set_input_purpose(Gtk.InputPurpose.FREE_FORM)
        inputrow.append(draft);self.draft=draft
        clear=Gtk.Button(label='清空');clear.add_css_class('clear')
        clear.connect('clicked',lambda *_:(draft.set_text(''),draft.grab_focus()))
        inputrow.append(clear);pane.append(inputrow)
        line=box(True,9)
        self.info=label('修改后点击保存即可生效','note',True);self.info.set_wrap(True)
        self.info.set_max_width_chars(31)
        line.append(self.info)
        reset=Gtk.Button(label='恢复默认');reset.add_css_class('clear')
        reset.connect('clicked',self.defaults);line.append(reset)
        apply=Gtk.Button(label='保存设置');apply.add_css_class('apply')
        apply.connect('clicked',self.save);line.append(apply)
        self.apply_button=apply;self.reset_button=reset
        pane.append(line)
        controller=Gtk.EventControllerKey.new()
        controller.set_propagation_phase(Gtk.PropagationPhase.CAPTURE)
        controller.connect('key-pressed',self.key_down)
        controller.connect('key-released',self.key_up)
        w.add_controller(controller)
        w.connect('notify::is-active',lambda win,_:None if win.is_active() else self.abort_capture())
        self.pending=False;self.last_mode=None;self.closed=False
        w.connect('close-request',self.closed_now)
        w.present()
        self.read()
        GLib.timeout_add_seconds(4,self.periodic)
    def navigate(self,nav,row):
        if row:self.tabs.set_visible_child_name(row.page_id)
    def page_changed(self,*_):
        self.abort_capture()
        name=self.tabs.get_visible_child_name()
        self.heading.set_text(self.captions[name])
        self.nav.select_row(self.navrows[name])
    def page(self,name,caption,icon):
        line=box(True,11);image=Gtk.Image.new_from_icon_name(icon);image.set_pixel_size(18)
        line.append(image);line.append(label(caption,'nav-label',True))
        row=Gtk.ListBoxRow();row.set_child(line);row.page_id=name;self.nav.append(row)
        self.navrows[name]=row;self.captions[name]=caption
        scroll=Gtk.ScrolledWindow()
        scroll.set_policy(Gtk.PolicyType.NEVER,Gtk.PolicyType.AUTOMATIC)
        scroll.set_min_content_height(260);scroll.set_vexpand(True)
        body=box(spacing=13);margin(body,1,9,5,0)
        body.set_valign(Gtk.Align.START);scroll.set_child(body)
        self.tabs.add_titled(scroll,name,caption)
        return body
    def group(self,parent,title):
        card=box();card.add_css_class('card');parent.append(card)
        body=box(spacing=12);margin(body,15,18,16,18);card.append(body)
        if title:body.append(label(title,'heading'))
        return body
    def hint(self,parent,text,style='sub'):
        line=label(text,style)
        line.set_wrap(True);line.set_max_width_chars(44)
        parent.append(line)
        return line
    def row(self,parent,title,control):
        row=box(True,10)
        row.append(label(title,'action',True));control.set_valign(Gtk.Align.CENTER)
        row.append(control);parent.append(row)
    def switch(self,parent,key,title):
        sw=Gtk.Switch();sw.set_active(self.prefs[key])
        self.row(parent,title,sw);self.toggles[key]=sw
    def combo(self,parent,title,choices,selected):
        labels=[item[1] for item in choices];ids=[item[0] for item in choices]
        widget=Gtk.DropDown.new_from_strings(labels)
        widget.set_selected(ids.index(selected) if selected in ids else 0)
        self.row(parent,title,widget)
        return widget,ids
    def open_downloads(self,*_):
        self.tabs.set_visible_child_name('downloads')

    def build_downloads(self):
        page=self.page('downloads','资源下载','folder-download-symbolic')
        self.download_stop=None
        self.download_rows={}
        top=self.group(page,'按需安装')
        self.hint(top,'拼音可直接使用。可选资源从上游获取，校验后安装到个人目录。下载并启用会立即生效。')
        actions=box(True,8)
        self.quick=Gtk.Button(label='一键配置常用词库')
        self.quick.add_css_class('apply')
        self.quick.connect('clicked',self.download,'recommended')
        self.everything=Gtk.Button(label='配置全部词库')
        self.everything.add_css_class('clear')
        self.everything.connect('clicked',self.download,'all')
        self.stop_button=Gtk.Button(label='取消')
        self.stop_button.add_css_class('clear')
        self.stop_button.connect('clicked',self.stop_download)
        self.stop_button.set_visible(False)
        for b in (self.quick,self.everything,self.stop_button):actions.append(b)
        top.append(actions)
        self.progress=Gtk.ProgressBar()
        self.progress.set_show_text(True)
        self.progress.set_visible(False)
        top.append(self.progress)
        self.download_info=self.hint(top,'常用组合包含白霜通用、成语、THUOCL 计算机和雾凇中英混输词库。')
        self.download_info.set_wrap_mode(Pango.WrapMode.WORD_CHAR)
        self.quick.set_tooltip_text(f"通用与技术词库 · {resources.size('recommended')/1048576:.1f} MiB")
        self.everything.set_tooltip_text(f"四组本地词库 · {resources.size('all')/1048576:.1f} MiB")
        packages=[
            ('离线语音与上下文',[
                ('lite','内存占用较小，适合日常短句'),
                ('general','支持语音热词，适合长句听写'),
                ('context','提取刚输入的人名、地名等，辅助选词与 General 听写'),
                ('preview','边说边显示草稿。需要另装 python-sherpa-onnx'),
                ('pro','仅供兼容性验证。当前运行库无法加载，下载后不会自动启用')]),
            ('本地扩展词库',[
                ('common','白霜 · 基础、扩展、复合词、热词和成语'),
                ('tech','白霜、清华 THUOCL、雾凇 · 计算机、AI 和中英混输'),
                ('subject','白霜、清华 THUOCL · 理工、财经、医学、法律和人文'),
                ('life','白霜 · 影音、游戏、体育、饮食和地名')])]
        for title,items in packages:
            group=self.group(page,title)
            for i,(key,detail) in enumerate(items):
                if i:group.append(Gtk.Separator())
                row=box(True,12)
                details=box(spacing=4)
                details.set_hexpand(True)
                mb=resources.size(key)/1048576
                size=f'{mb:.1f} MiB' if mb<1024 else f'{mb/1024:.2f} GiB'
                details.append(label(resources.LABELS[key]+'   ·   '+size,'section'))
                description=self.hint(details,detail)
                description.set_max_width_chars(29)
                button=Gtk.Button()
                button.set_valign(Gtk.Align.CENTER)
                button.add_css_class('clear')
                button.connect('clicked',self.download,key)
                row.append(details)
                row.append(button)
                group.append(row)
                self.download_rows[key]=button
        self.hint(page,'已安装词库可在「键盘输入」中独立开关。取消下载会保留已接收的部分，重试时尝试续传。','note')
        links=box(True,12)
        for text,url in (('官方下载','https://shurufa.doubao.com/pc'),
                         ('来源与许可','https://github.com/xbsbcb/doubao-arch/blob/main/docs/third-party.md')):
            links.append(Gtk.LinkButton.new_with_label(url,text))
        page.append(links)
        self.refresh_downloads()

    def refresh_downloads(self):
        cfg=pref.load()
        current=local.active_key(cfg) if cfg['voice']=='local' else None
        available=resources.counts()
        busy=bool(self.download_stop) or self.model_busy
        for key,button in self.download_rows.items():
            present=resources.installed(key)
            active=False
            if key in resources.GROUPS:
                bit=resources.GROUPS[key]
                self.groups[bit].set_sensitive(present)
                active=bool(cfg['vocabulary']&bit)
            elif key=='context':
                active=cfg['context_entities'] and cfg['voice_context']
            elif key=='preview':
                active=preview_available() and cfg['voice_display'] in ('preview','inline')
            else:
                active=key==current
            if key=='pro':
                caption='已下载' if present else '仅下载'
            elif key=='preview' and present and not preview_available():
                caption='缺少运行库'
            elif active and present:
                caption='使用中' if key in local.BUILTINS else '已启用'
            elif present:
                caption='启用'
            else:
                caption='下载并启用'
            button.set_label(caption)
            button.set_sensitive(not busy and not (present and (active or key=='pro' or caption=='缺少运行库')))
        self.quick.set_sensitive(not busy)
        self.everything.set_sensitive(not busy)
        self.count_label.set_text(f"共 {available['entries']:,} 条，按拼音和词语去重。" if available['entries'] else '基础拼音已就绪。可在「资源下载」中添加词库。')
        self.toggles['context_entities'].set_sensitive(resources.installed('context'))

    def stop_download(self,*_):
        if self.download_stop:
            self.download_stop.set()
            self.stop_button.set_sensitive(False)
            self.download_info.set_text('正在取消…')

    def download(self,button,key):
        if self.model_busy or self.download_stop or self.closed:return
        cancel=threading.Event()
        self.download_stop=cancel
        self.stop_button.set_sensitive(True)
        self.stop_button.set_visible(True)
        self.progress.set_fraction(0)
        self.progress.set_visible(True)
        self.model_lock(True)
        self.forget.set_sensitive(False)
        app=self.w.get_application()
        app.hold()
        def check():
            if cancel.is_set():raise resources.Cancelled('已取消，原有资源仍可用')
        def progress(message,ratio):
            if not self.closed and self.download_stop is cancel and not cancel.is_set():
                self.progress.set_fraction(ratio)
                self.download_info.set_text(message)
                self.feedback(f'{message} · {ratio:.0%}')
            return False
        def finish(message,delta,failed):
            try:
                if self.closed:return False
                self.download_stop=None
                self.progress.set_visible(False)
                self.stop_button.set_visible(False)
                self.download_info.set_text(message)
                self.feedback(message,failed)
                self.prefs.update(delta)
                for name in ('voice_context','context_entities'):
                    if name in delta:self.toggles[name].set_active(delta[name])
                if 'vocabulary' in delta:
                    selected=resources.PRESETS.get(key,(key,))
                    for name in selected:
                        self.groups[resources.GROUPS[name]].set_active(True)
                if 'offline_model' in delta:
                    self.last_model=delta['offline_model']
                    self.model.set_selected(self.models.index(self.last_model))
                    self.fallback.set_selected(self.fallbacks.index(self.last_model))
                    self.voice.set_selected(self.voices.index('local'))
                    self.consent.set_active(False)
                if 'voice_display' in delta:
                    self.output.set_selected(self.output_modes.index(delta['voice_display']))
                self.model_lock(False)
                self.forget.set_sensitive(pref.KEYFILE.exists())
                self.saved_voice_label()
                self.voice_changed()
                self.output_changed()
                if not self.pending:self.read()
            finally:
                app.release()
            return False
        def task():
            try:
                message,delta=resources.install([key],lambda m,r:GLib.idle_add(progress,m,r),check)
            except Exception as exc:
                GLib.idle_add(finish,str(exc) or '安装未完成，请重试',{},True)
            else:
                GLib.idle_add(finish,message,delta,False)
        threading.Thread(target=task,name='doubao-resource-install',daemon=True).start()

    def build_shortcuts(self):
        page=self.page('keys','快捷键','preferences-desktop-keyboard-shortcuts-symbolic')
        group=self.group(page,'按键设置')
        self.hint(group,'点击按键后直接按下新组合。Esc 取消修改，退格可关闭可选快捷键。')
        for name,desc in pref.LABELS.items():
            b=Gtk.Button(label=pref.pretty(self.prefs['keys'][name]))
            b.set_size_request(182,-1);b.add_css_class('binding')
            b.connect('clicked',self.edit_key,name)
            self.keybuttons[name]=b
            self.row(group,desc,b)
        self.hint(group,'全局切换键由桌面管理。通用桌面请绑定 doubao-arch toggle，niri 可引用保存设置时生成的 shortcut.kdl。')
        group=self.group(page,'按键行为')
        self.shifts,self.shift_names=self.combo(group,'轻按 Shift 切中英文',
            [('both','左右 Shift'),('left','仅左 Shift'),('right','仅右 Shift'),('off','关闭')],self.prefs['shift'])
        self.delay,self.delays=self.combo(group,'开始录音前按住',
            [(150,'0.15 秒'),(230,'0.23 秒'),(350,'0.35 秒'),(500,'0.5 秒'),(750,'0.75 秒')],self.prefs['hold_ms'])
    def build_pinyin(self):
        page=self.page('pinyin','键盘输入','input-keyboard-symbolic')
        group=self.group(page,'联想与候选')
        self.switch(group,'predict','上屏后显示下一词联想')
        self.expiry,self.expiries=self.combo(group,'联想显示时长',[(2000,'2 秒'),(3500,'3.5 秒'),(5000,'5 秒'),(8000,'8 秒')],self.prefs['predict_ms'])
        self.expiry.set_sensitive(self.prefs['predict'])
        self.toggles['predict'].connect('notify::active',lambda sw,_:self.expiry.set_sensitive(sw.get_active()))
        self.hint(group,'开启后，选词并短暂停顿才会显示联想。继续打字时自动收起。')
        group.append(Gtk.Separator())
        self.switch(group,'context','按最近选词调整拼音候选')
        self.switch(group,'context_entities','上下文辅助 · Context 1.1')
        self.hint(group,'在当前输入框中，优先显示刚输入过的人名、地名和机构名。关闭下一词联想后仍可使用。')
        self.switch(group,'chinese_punct','使用中文标点')
        group=self.group(page,'本地扩展词库')
        self.count_label=self.hint(group,'')
        add=Gtk.Button(label='下载和配置词库')
        add.add_css_class('clear');add.connect('clicked',self.open_downloads)
        group.append(add)
        for key,bit,heading in [('common',1,'通用、复合词与成语'),('tech',2,'编程、AI 与中英混输'),('subject',4,'理工、人文、财经与法律'),('life',8,'游戏、生活与地名')]:
            sw=Gtk.Switch()
            sw.set_active(resources.installed(key) and bool(self.prefs['vocabulary']&bit))
            self.row(group,heading,sw);self.groups[bit]=sw
    def build_phrases(self):
        page=self.page('phrases','常用语','view-list-symbolic')
        group=self.group(page,'个人词典')
        self.hint(group,'每行填写一组拼音和词语，中间用空格隔开。个人词条优先显示。')
        self.hint(group,'例如  gd Godot  或  shurufa 豆包输入法','ok')
        self.phrases=Gtk.TextView();self.phrases.set_wrap_mode(Gtk.WrapMode.WORD_CHAR)
        self.phrases.set_left_margin(10);self.phrases.set_right_margin(10)
        self.phrases.set_top_margin(8);self.phrases.set_bottom_margin(8)
        self.phrases.get_buffer().set_text(chr(10).join(p+'  '+w for p,w in self.prefs['phrases']))
        scroll=Gtk.ScrolledWindow();scroll.set_min_content_height(214);scroll.set_child(self.phrases)
        group.append(scroll)
        self.hint(group,'常用语只保存在这台电脑上。恢复默认设置会保留已有词条。','note')
    def build_appearance(self):
        page=self.page('appearance','外观','applications-graphics-symbolic')
        group=self.group(page,'候选窗')
        installed={face.get_name() for face in self.w.get_pango_context().list_families()}
        installed.update((self.prefs['font_family'],pref.DEFAULTS['font_family']))
        preferred=['Source Han Sans CN','PingFang SC','Noto Sans CJK SC','Noto Serif CJK SC','SimSun','KaiTi','FangSong']
        self.families=[f for f in preferred if f in installed]+sorted(installed-set(preferred),key=str.casefold)
        self.family=Gtk.DropDown.new_from_strings(self.families)
        self.family.set_enable_search(True)
        self.family.set_selected(self.families.index(self.prefs['font_family']))
        # Keep long font names from stretching the settings window.
        factory=Gtk.SignalListItemFactory()
        def setup(factory,item):
            text=Gtk.Label(xalign=0);text.set_ellipsize(Pango.EllipsizeMode.END)
            text.set_width_chars(21);text.set_max_width_chars(24);item.set_child(text)
        factory.connect('setup',setup)
        factory.connect('bind',lambda factory,item:item.get_child().set_text(item.get_item().get_string()))
        self.family.set_factory(factory)
        self.row(group,'字体',self.family)
        self.size=Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL,12,34,1)
        self.size.set_value(self.prefs['font_size']);self.size.set_digits(0)
        self.size.set_size_request(209,-1);self.size.set_round_digits(0)
        self.size_label=label('','section');self.size_label.set_width_chars(6)
        line=box(True,8);line.append(self.size);line.append(self.size_label)
        self.row(group,'字号',line)
        self.hint(group,'检测到 Noctalia 配色时自动跟随桌面。所选字体缺少汉字时，使用系统中文字体。')
        group.append(Gtk.Separator())
        self.switch(group,'fixed_chat_panel','Codex / ChatGPT 候选窗固定在屏幕中央')
        self.hint(group,'默认跟随光标。如果下方候选被截断，可开启固定位置。仅在 niri 下对这两个应用生效，其他应用不变。')
        sample=self.group(page,'实时预览')
        card=box(spacing=3);card.add_css_class('preview')
        card.set_halign(Gtk.Align.CENTER);card.set_size_request(288,-1);sample.append(card)
        self.samples=[]
        for i,text in enumerate(["dou'bao",'1    豆包','2    豆宝','3    豆堡']):
            part=label(text,'candidate' if i else 'spelling')
            if i==1:part.add_css_class('selected')
            card.append(part);self.samples.append(part)
            if not i:card.append(Gtk.Separator())
        self.family.connect('notify::selected',self.preview)
        self.size.connect('value-changed',self.preview);self.preview()
    def preview(self,*_):
        px=round(self.size.get_value())
        self.size_label.set_text(f'{px} px')
        family=self.families[self.family.get_selected()]
        for i,part in enumerate(self.samples):
            attrs=Pango.AttrList.new()
            attrs.insert(Pango.attr_family_new(family))
            attrs.insert(Pango.attr_size_new_absolute((px if i else max(12,px-1))*Pango.SCALE))
            part.set_attributes(attrs)
    def build_voice(self):
        page=self.page('voice','语音输入','audio-input-microphone-symbolic')
        group=self.group(page,'识别方式')
        self.voice,self.voices=self.combo(group,'语音识别',
            [('local','只用离线模型'),('seed','在线 · Seed ASR 2.0')],self.prefs['voice'])
        self.local=box(spacing=13);page.append(self.local)
        group=self.group(self.local,'离线模型')
        self.model_busy=False
        self.candidates={}
        self.last_model=local.active_key(self.prefs) or 'general'
        download=Gtk.Button(label='下载语音模型与上下文')
        download.add_css_class('clear');download.connect('clicked',self.open_downloads)
        group.append(download)
        self.model,self.models=self.combo(group,'选择模型',
            [('general','通用版 · General 1.8'),('lite','轻量版 · LiteASR'),
             ('pro','精准版 · Pro 1.5'),('custom','自选本地模型')],self.last_model)
        self.model_info=self.hint(group,'')
        self.model_info.set_wrap_mode(Pango.WrapMode.WORD_CHAR)
        group.append(Gtk.Separator())
        self.choose_model=Gtk.Button(label='选择文件…');self.choose_model.add_css_class('clear')
        self.choose_model.connect('clicked',self.select_model_file)
        self.row(group,'更换本地模型文件',self.choose_model)
        self.hint(group,'选择或拖入可信的豆包 .model 或 .flute 文件。Pro 和自选文件会先用中文样音验证，不使用麦克风。')
        drop=Gtk.DropTarget.new(Gio.File,Gdk.DragAction.COPY)
        drop.connect('drop',self.drop_model)
        group.add_controller(drop)
        status=box(True,7)
        self.model_spinner=Gtk.Spinner();self.model_spinner.set_visible(False)
        status.append(self.model_spinner)
        self.model_result=label('','note',True)
        self.model_result.set_wrap(True);self.model_result.set_max_width_chars(43)
        self.model_result.set_wrap_mode(Pango.WrapMode.WORD_CHAR)
        status.append(self.model_result);group.append(status)
        self.fallback,self.fallbacks=self.combo(group,'加载失败时使用',
            [('general','General 1.8'),('lite','LiteASR')],local.backup_key(self.prefs))
        self.fallback_row=self.fallback.get_parent()
        self.fallback.set_tooltip_text('仅在本机重试，不发送音频到云端')
        group=self.group(self.local,'识别辅助')
        self.output,self.output_modes=self.combo(group,'听写上屏方式',
            [('inline','边说边写，结束时优化'),('preview','浮窗预览，结束上屏'),
             ('segments','按停顿分段上屏'),('final','结束后上屏')],
            self.prefs['voice_display'])
        self.output_note=self.hint(group,'')
        self.output.connect('notify::selected',self.output_changed)
        self.output_changed()
        group.append(Gtk.Separator())
        self.switch(group,'voice_context','语音上下文辅助 · Context 1.1')
        self.voice_note=self.hint(group,'')
        self.hint(self.local,'点按录音和按住说话均可连续听写 1 小时，时间到自动定稿。离线识别在本机完成，不上传录音或输入内容。','note')
        self.cloud=self.group(page,'在线语音')
        self.hint(self.cloud,'在线模式会把录音实时发送至火山引擎，可能产生费用。已发送的音频无法撤回。','error')
        if not ((ROOT/'online-py/websockets').is_dir() or importlib.util.find_spec('websockets')):
            self.hint(self.cloud,'需要安装 python-websockets 才能连接在线服务。','error')
        self.hint(self.cloud,'使用火山引擎的豆包语音 API，需单独开通。豆包输入法账号不能直接代替 API Key。')
        self.resource,self.resources=self.combo(self.cloud,'计费资源',
            [('volc.seedasr.sauc.duration','按语音时长'),('volc.seedasr.sauc.concurrent','并发包月')],self.prefs['resource'])
        self.cloud.append(label('豆包语音 API Key','section'))
        self.key=Gtk.PasswordEntry();self.key.set_show_peek_icon(True)
        self.key.set_property('placeholder-text','已保存，留空则不修改' if pref.KEYFILE.exists() else '仅在本机填写，不要发到聊天中')
        self.cloud.append(self.key)
        self.hint(self.cloud,'密钥单独保存于仅本用户可读的配置文件。只发送音频，不附带键盘文字。','note')
        self.consent=Gtk.CheckButton(label='允许按语音快捷键时向火山引擎发送录音')
        self.consent.set_active(self.prefs['voice']=='seed' and self.prefs.get('cloud_consent',False))
        self.cloud.append(self.consent)
        actions=box(True,8)
        link=Gtk.LinkButton.new_with_label('https://console.volcengine.com/speech/app','豆包语音控制台')
        actions.append(link)
        self.forget=Gtk.Button(label='移除密钥');self.forget.add_css_class('clear')
        self.forget.set_sensitive(pref.KEYFILE.exists());self.forget.connect('clicked',self.delete_key)
        actions.append(self.forget);self.cloud.append(actions)
        self.model.connect('notify::selected',self.model_changed)
        self.voice.connect('notify::selected',self.voice_changed)
        self.voice_changed()
        if local.active_key(self.prefs) and self.last_model!=self.prefs['offline_model']:
            self.model_message('之前的模型或运行库已变更，当前使用 '+local.title(self.last_model)+'。请重新验证。','error')
        else:
            self.saved_voice_label()
    def output_changed(self,*_):
        mode=self.output_modes[self.output.get_selected()]
        if mode in ('inline','preview') and not preview_available():
            self.output_note.set_text('实时预览未就绪，当前在结束后上屏。请下载预览模型并安装 python-sherpa-onnx。')
            return
        self.output_note.set_text({
            'inline':'边说边显示草稿，长段落会自动确认，结束时修正余下内容。Esc 只取消未确认的草稿。',
            'preview':'录音窗实时预览中文草稿，结束后用所选模型定稿并一次上屏。Esc 可取消全文。',
            'segments':'说话停顿后，豆包确认的句子会陆续写入输入框。Esc 只取消尚未写入的部分。',
            'final':'仅显示录音计时，结束后一次上屏。不运行实时预览模型。',
        }[mode])
    def model_message(self,text,style='note'):
        self.model_result.set_text(text)
        for name in ('note','error','ok'):self.model_result.remove_css_class(name)
        self.model_result.add_css_class(style)
    def saved_voice_label(self):
        cfg=self.prefs
        if cfg['voice']=='seed':
            self.model_message('当前使用在线语音，切换离线识别后请保存。')
            return
        key=local.active_key(cfg)
        if not key:
            self.model_message('尚未安装离线语音，拼音可正常使用。请先到「资源下载」选择模型。')
            return
        self.model_message('当前使用 '+local.title(key,cfg['verified_models']),'ok')
    def voice_changed(self,*_):
        offline=self.voices[self.voice.get_selected()]=='local'
        self.local.set_visible(offline);self.cloud.set_visible(not offline)
        key=self.models[self.model.get_selected()]
        name=self.candidates['custom'].record['name'] if 'custom' in self.candidates else local.title('custom',self.prefs['verified_models'])
        desc={
            'general':'442 MiB  ·  日常离线听写，支持上下文热词。',
            'lite':'177 MiB  ·  内存占用更小，适合短句听写。',
            'pro':'1.38 GiB  ·  精准离线语音识别。通过中文样音验证后可启用。',
            'custom':'已选文件  '+name,
        }[key]
        if key in resources.MODELS and not resources.installed(key):
            desc+='  尚未下载。'
        self.model_info.set_text(desc)
        self.fallback_row.set_visible(key in local.OPTIONAL)
        self.toggles['voice_context'].set_sensitive(key=='general' and resources.installed('context'))
        self.voice_note.set_text('将常用语和本输入框里刚提到的人名、地名等作为本地热词。切换输入框后清除临时上下文。' if key=='general' else '语音热词仅在通用版 General 中启用。键盘上下文仍可独立使用。')
    def model_changed(self,*_):
        if self.model_busy:return
        key=self.models[self.model.get_selected()]
        if key==self.last_model:
            self.voice_changed()
            return
        if key not in self.candidates and not local.verified(key,self.prefs['verified_models']):
            if key in resources.MODELS and not resources.installed(key):
                self.model.set_selected(self.models.index(self.last_model))
                self.open_downloads()
                self.feedback('请先下载 '+local.title(key))
            elif key=='pro':
                self.verify_model('pro')
            else:
                # Leave the last usable selection in place while the chooser is open.
                self.model.set_selected(self.models.index(self.last_model))
                self.select_model_file()
            return
        self.last_model=key
        self.voice_changed()
        if key==self.prefs['offline_model'] and key not in self.candidates:
            self.saved_voice_label()
        else:self.model_message('点击“保存设置”后切换模型。','ok')
    def drop_model(self,target,file,x,y):
        if self.model_busy or self.closed or not file.get_path():return False
        self.verify_model('custom',file.get_path())
        return True
    def select_model_file(self,*_):
        if self.model_busy:return
        dialog=Gtk.FileDialog()
        dialog.set_title('选择豆包离线语音模型')
        types=Gio.ListStore.new(Gtk.FileFilter)
        models=Gtk.FileFilter();models.set_name('豆包离线模型（.model、.flute）')
        for suffix in ('model','flute'):models.add_suffix(suffix)
        types.append(models)
        other=Gtk.FileFilter();other.set_name('所有文件');other.add_pattern('*');types.append(other)
        dialog.set_filters(types);dialog.set_default_filter(models)
        def chosen(dialog,result):
            try:file=dialog.open_finish(result)
            except GLib.Error as exc:
                if not exc.matches(Gtk.DialogError.quark(),Gtk.DialogError.DISMISSED) and not self.closed:
                    self.model_message('文件选择器未能打开，请检查桌面文件服务。','error')
                return
            if self.closed or not file:return
            path=file.get_path()
            if not path:
                self.model_message('请从本机选择模型文件。','error')
                return
            self.verify_model('custom',path)
        dialog.open(self.w,None,chosen)
    def model_lock(self,busy):
        self.model_busy=busy
        for widget in (self.voice,self.model,self.choose_model,self.apply_button,self.reset_button):
            widget.set_sensitive(not busy)
        self.model_spinner.set_visible(busy and not getattr(self,'download_stop',None))
        self.model_spinner.set_spinning(busy and not getattr(self,'download_stop',None))
        if hasattr(self,'download_rows'):self.refresh_downloads()
    def verify_model(self,key,path=None):
        if self.model_busy or self.closed:return
        self.model_lock(True)
        self.voice_changed()
        self.model_message('正在验证 '+local.title(key)+'，当前语音仍可使用…')
        app=self.w.get_application()
        app.hold()
        def complete(candidate,message):
            try:
                if self.closed:
                    if candidate:candidate.close()
                    return False
                if candidate:
                    if key in self.candidates:self.candidates[key].close()
                    self.candidates[key]=candidate
                    self.last_model=key
                    self.model_message('已通过中文样音验证，点击“保存设置”后使用。','ok')
                else:
                    current=local.active_key(self.prefs)
                    active='在线识别' if self.prefs['voice']=='seed' else local.title(current,self.prefs['verified_models'])
                    self.model_message(local.title(key)+' · '+message+'。仍使用 '+active+'。','error')
                self.model.set_selected(self.models.index(self.last_model))
                self.voice_changed()
                self.model_lock(False)
            finally:app.release()
            return False
        def run():
            try:result=local.check(key,path)
            except local.ModelError as exc:GLib.idle_add(complete,None,str(exc))
            except Exception:GLib.idle_add(complete,None,'未能完成本地验证')
            else:GLib.idle_add(complete,result,None)
        threading.Thread(target=run,name='doubao-model-check',daemon=True).start()
    def discard_candidates(self):
        for candidate in self.candidates.values():candidate.close()
        self.candidates.clear()
    def delete_key(self,*_):
        current=pref.load();current['voice']='local';pref.save(current)
        pref.KEYFILE.unlink(missing_ok=True)
        self.prefs['voice']='local';self.prefs['cloud_consent']=False
        self.voice.set_selected(0);self.consent.set_active(False);self.key.set_text('')
        self.saved_voice_label()
        self.key.set_property('placeholder-text','仅在本机填写')
        self.forget.set_sensitive(False);self.feedback('已移除密钥并切换到本地语音')
    def feedback(self,text,error=False):
        self.info.set_text(text)
        for style in ('note','error','ok'):self.info.remove_css_class(style)
        self.info.add_css_class('error' if error else 'ok')
    def abort_capture(self):
        if not self.capture:return
        b=self.keybuttons[self.capture]
        b.remove_css_class('recording')
        b.set_label(pref.pretty(self.prefs['keys'][self.capture]))
        self.capture=None;self.pressed=None
        if self.inhibited:
            try:self.w.get_surface().restore_system_shortcuts()
            except Exception:pass
            self.inhibited=False
    def edit_key(self,b,name):
        previous=self.capture
        self.abort_capture()
        if previous==name:
            self.feedback('已取消修改');return
        b.grab_focus();self.capture=name;self.pressed=None
        b.set_label('请按新快捷键…');b.add_css_class('recording')
        self.feedback('按下新组合键，Esc 取消，退格可关闭可选键')
        try:
            self.w.get_surface().inhibit_system_shortcuts(None);self.inhibited=True
        except Exception:pass
    def assign(self,value):
        field=self.capture
        if not field:return
        old=self.prefs['keys'][field]
        self.prefs['keys'][field]=value
        self.prefs['shift']=self.shift_names[self.shifts.get_selected()]
        try:pref.validate(self.prefs)
        except ValueError as exc:
            self.prefs['keys'][field]=old;self.feedback(str(exc),True);return
        self.abort_capture()
        self.feedback('已录入，点“保存设置”生效')
    def key_down(self,controller,keyval,code,state):
        if not self.capture:return False
        name=Gdk.keyval_name(Gdk.keyval_to_lower(keyval)) or ''
        mods=Gdk.ModifierType
        if name=='Escape' and self.capture!='cancel':
            self.abort_capture();self.feedback('已取消修改');return True
        if name=='BackSpace' and self.capture not in ('language','fallback','cancel'):
            self.assign('off');return True
        if name in pref.SINGLE or name in ('Super_L','Super_R','Meta_L','Meta_R'):
            self.pressed=name;return True
        self.pressed=None
        keys=[n for bit,n in ((mods.SUPER_MASK,'Super'),(mods.CONTROL_MASK,'Control'),(mods.ALT_MASK,'Alt'),(mods.SHIFT_MASK,'Shift')) if state&bit]
        self.assign('+'.join(keys+[name]))
        return True
    def key_up(self,controller,keyval,code,state):
        if self.capture=='hold' and self.pressed and self.pressed==Gdk.keyval_name(keyval):
            self.assign(self.pressed)
        self.pressed=None
    def defaults(self,*_):
        if self.model_busy:return
        self.discard_candidates()
        self.abort_capture()
        self.prefs['keys']=copy.deepcopy(pref.DEFAULTS['keys'])
        for k,b in self.keybuttons.items():b.set_label(pref.pretty(self.prefs['keys'][k]))
        for key,sw in self.toggles.items():sw.set_active(pref.DEFAULTS[key])
        for bit,sw in self.groups.items():sw.set_active(sw.get_sensitive() and bool(pref.DEFAULTS['vocabulary']&bit))
        self.shifts.set_selected(0);self.delay.set_selected(1);self.expiry.set_selected(1)
        self.voice.set_selected(0);self.consent.set_active(False)
        self.model.set_selected(self.models.index(local.active_key(pref.DEFAULTS) or 'general'))
        self.saved_voice_label()
        self.fallback.set_selected(0)
        self.output.set_selected(0)
        self.family.set_selected(self.families.index(pref.DEFAULTS['font_family']))
        self.size.set_value(pref.DEFAULTS['font_size'])
        self.feedback('已恢复默认选项，个人词典保留。点击保存生效')
    def save(self,*_):
        if self.model_busy:return
        self.abort_capture()
        try:
            data=copy.deepcopy(self.prefs)
            data['shift']=self.shift_names[self.shifts.get_selected()]
            data['hold_ms']=self.delays[self.delay.get_selected()]
            data['predict_ms']=self.expiries[self.expiry.get_selected()]
            data['voice']=self.voices[self.voice.get_selected()]
            data['offline_model']=self.models[self.model.get_selected()]
            data['voice_display']=self.output_modes[self.output.get_selected()]
            data['fallback_model']=self.fallbacks[self.fallback.get_selected()]
            data['font_family']=self.families[self.family.get_selected()]
            data['font_size']=round(self.size.get_value())
            data['resource']=self.resources[self.resource.get_selected()]
            for key,sw in self.toggles.items():data[key]=sw.get_active()
            data['vocabulary']=sum(bit for bit,sw in self.groups.items() if sw.get_active())
            buf=self.phrases.get_buffer()
            data['phrases']=pref.parse_phrases(buf.get_text(buf.get_start_iter(),buf.get_end_iter(),False))
            if data['voice']=='seed' and not self.consent.get_active():
                self.tabs.set_visible_child_name('voice')
                raise ValueError('启用在线识别前，请确认允许发送录音')
            data['cloud_consent']=data['voice']=='seed' and self.consent.get_active()
            pref.validate(data)
            chosen=data['offline_model']
            if chosen in self.candidates:
                candidate=self.candidates[chosen]
                candidate.install()
                data['verified_models'][chosen]=candidate.record
            pref.save(data,self.key.get_text() if data['voice']=='seed' else '')
            self.discard_candidates()
            self.key.set_text('');self.forget.set_sensitive(pref.KEYFILE.exists())
            if pref.KEYFILE.exists():self.key.set_property('placeholder-text','已保存，留空则不修改')
            self.prefs=data;self.feedback('已保存，下次输入时生效')
            self.refresh_downloads()
            self.saved_voice_label()
            self.voice_changed()
            if self.last_mode:self.show({'mode':self.last_mode})
        except (OSError,ValueError,subprocess.SubprocessError) as exc:self.feedback(str(exc),True)
    def closed_now(self,w):
        self.stop_download()
        self.discard_candidates()
        self.abort_capture()
        self.closed=True
        return False
    def periodic(self):
        if self.closed:return False
        if not self.pending:self.read()
        return True
    def change_login(self,widget):
        if not self.login_sync and not self.pending:
            self.read('login on' if widget.get_active() else 'login off')
    def show(self,current):
        if 'login' in current:
            self.login_sync=True
            self.login.set_active(current['login'])
            self.login_sync=False
        self.last_mode=mode=current.get('mode')
        for k,b in self.buttons.items():
            if k==mode:b.add_css_class('chosen')
            else:b.remove_css_class('chosen')
        if mode=='doubao':
            self.badge.set_text('豆包已启用')
            cfg=pref.load()
            key=local.active_key(cfg)
            text='在线语音 · 已授权' if cfg['voice']=='seed' else ('离线语音 · '+local.title(key) if key else '拼音可用 · 语音未下载')
        elif mode=='fcitx5':
            self.badge.set_text('Fcitx5 已启用')
            text='登录后默认启用豆包' if current.get('login') else '使用系统输入法'
        else:
            self.badge.set_text('未连接');text='选择输入法即可重连'
        self.detail.set_text(text)
    def choose(self,btn,mode):
        if not self.pending and mode!=self.last_mode:self.read(mode)
    def read(self,cmd='status'):
        self.pending=True
        self.login.set_sensitive(False)
        self.detail.remove_css_class('error')
        if cmd!='status':
            for b in self.buttons.values():b.set_sensitive(False)
            self.detail.set_text('正在应用，请稍候…')
        def finish(p,res):
            try:
                ok,out,err=p.communicate_utf8_finish(res)
                if p.get_successful() and ok:self.show(json.loads(out))
                else:raise RuntimeError((err or '').strip().split('\n')[-1][:110])
            except Exception as exc:
                self.last_mode=None
                self.detail.add_css_class('error');self.detail.set_text(str(exc) or '未能切换，请检查输入法服务或选择 Fcitx5 兜底。')
            finally:
                self.pending=False
                self.login.set_sensitive(True)
                for b in self.buttons.values():b.set_sensitive(True)
        process=Gio.Subprocess.new([sys.executable,'-I',str(ROOT/'control.py'),*cmd.split(),'--quiet'],
                         Gio.SubprocessFlags.STDOUT_PIPE|Gio.SubprocessFlags.STDERR_PIPE)
        process.communicate_utf8_async(None,None,finish)

def run():
    app=Gtk.Application(application_id='io.local.DoubaoArch.Settings')
    def activate(app):
        if app.get_active_window():app.get_active_window().present();return
        css=Gtk.CssProvider()
        def refresh():
            stamp=colors.signature()
            if getattr(app,'last_palette',object())!=stamp:
                style=colors.css(STYLE)
                if style!=STYLE or not hasattr(app,'last_palette'):
                    css.load_from_data(style)
                    app.last_palette=stamp
            return True
        refresh()
        GLib.timeout_add_seconds(2,refresh)
        Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(),css,Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        app.control=Window(app)
    app.connect('activate',activate)
    return app.run([sys.argv[0]])
