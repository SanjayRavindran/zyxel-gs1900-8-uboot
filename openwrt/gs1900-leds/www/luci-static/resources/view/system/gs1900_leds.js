'use strict';
'require view';
'require form';

return view.extend({
	render: function() {
		var m, s, o;

		m = new form.Map('gs1900_leds', _('GS1900-8 Port LEDs'),
			_('Control the ZyXEL GS1900-8 A1 RTL8380M 1-LED/port controller (lan1-lan8). ' +
			  'The green System LED is configured under System -> LED Configuration.'));

		s = m.section(form.NamedSection, 'main', 'global', _('Global Settings'));
		s.anonymous = true;

		o = s.option(form.Flag, 'enabled', _('Enable Port LED Management'));
		o.rmempty = false;

		o = s.option(form.ListValue, 'mode', _('Global Mode'));
		o.value('hw', _('Hardware Automatic (Link / Activity)'));
		o.value('custom', _('Per-Port Custom Override'));
		o.value('off', _('All Port LEDs Off'));
		o.rmempty = false;

		o = s.option(form.Value, 'led_glb_ctrl', _('LED_GLB_CTRL (0xbb00a000)'));
		o.default = '0x2f396a09';
		o.depends('mode', 'custom');

		o = s.option(form.Value, 'led_mode_ctrl', _('LED_MODE_CTRL (0xbb00a004)'));
		o.default = '0x3e007dea';
		o.depends('mode', 'custom');

		o = s.option(form.Value, 'led_mode_sel', _('LED_MODE_SEL (0xbb001004)'));
		o.default = '0x00000004';
		o.depends('mode', 'custom');

		o = s.option(form.Value, 'led_p_en_ctrl', _('LED_P_EN_CTRL (0xbb00a008)'));
		o.default = '0x0000ff00';
		o.depends('mode', 'custom');

		s = m.section(form.GridSection, 'port', _('Per-Port LED Mode'));
		s.anonymous = false;
		s.addremove = false;
		s.sortable = false;

		o = s.option(form.DummyValue, 'port', _('Switch Port'));
		o.readonly = true;

		o = s.option(form.ListValue, 'mode', _('LED Mode'));
		o.value('hw', _('Hardware (Link/Activity)'));
		o.value('on', _('Force On'));
		o.value('off', _('Force Off'));
		o.value('blink', _('Blink Slow'));
		o.value('blink_fast', _('Blink Fast'));
		o.rmempty = false;

		return m.render();
	}
});
