// license:BSD-3-Clause
// Test model of the 3Com 3C574-TX (RoadRunner) for the BeOS driver. Register knowledge from NetBSD elink3reg.h/elink3.c;
// start of the CIS, CCR base 0x10000, index 1, W0 contents and FIFO split from the real card (log of 2026-12-18).
#pragma once
#include "bus/pccard/pccard.h"
#include "dinetwork.h"
#include <deque>
#include <vector>
class el574_device : public device_t, public device_pccard_interface, public device_network_interface
{
public:
	el574_device(const machine_config &mconfig, const char *tag, device_t *owner, uint32_t clock = 0);
	virtual uint16_t read_memory(offs_t, uint16_t) override { return 0xffff; }
	virtual void write_memory(offs_t, uint16_t, uint16_t) override {}
	virtual uint16_t read_reg(offs_t o, uint16_t) override
	{
		if (o < m_cis.size()) return 0xff00 | m_cis[o];
		if (o == 0x8000) return 0xff00 | m_cor;
		if (o == 0x8001) return 0xff80;
		return 0xffff;
	}
	virtual void write_reg(offs_t o, uint16_t d, uint16_t m) override
	{
		if (o == 0x8000 && (m & 0xff)) { if (d & 0x80) chipreset(); m_cor = d & 0x7f; osd_printf_info("el574: COR %02x\n", m_cor); irq(); }
	}
	virtual void recv_cb(u8 *buf, int len) override
	{
		if (!m_rxen || !connected()) return;
		bool const bc = std::all_of(buf, buf + 6, [](u8 x) { return x == 0xff; });
		bool mine = true;
		for (int i = 0; i < 6; i++) mine &= buf[i] == u8(m_w[2][i / 2] >> (8 * (i & 1)));
		if (!((m_filter & 8) || (mine && (m_filter & 1)) || (bc && (m_filter & 4)) || (!bc && (buf[0] & 1) && (m_filter & 2)))) return;
		size_t full = 0; for (auto &p : m_rx) full += p.size() + 4;
		if (full + len > 32768) { m_lost++; return; }
		std::vector<u8> p(buf, buf + len); if (p.size() < 60) p.resize(60);
		m_rx.push_back(p); if (m_rx.size() == 1) m_rpos = 0;
		irq();
	}
	virtual uint16_t read_io(offs_t o, uint16_t m) override
	{
		int const r = (o << 1) & 0x1f;
		if (!(m_cor & 0x3f)) return 0xffff;
		if (machine().side_effects_disabled()) return 0;
		if (r == 0x0e) return m_win << 13 | status() | m_latch;
		if (r >= 0x10)
		{
			if (m_win != 1) { bad("Read", r); return 0xffff; }
			switch (r)
			{
			case 0x10: case 0x12: { uint16_t d = 0; if (m & 0xff) d |= fifo(); if (m & 0xff00) d |= fifo() << 8; return d; }
			case 0x18: return m_rx.empty() ? 0x8000 : uint16_t(m_rx.front().size());
			case 0x1a: return m_txs.empty() ? 0 : m_txs.front() << 8;
			}
			return 0;
		}
		switch (m_win << 8 | r)
		{
		case 0x000: return 0x6d50;
		case 0x002: return 0x4057;
		case 0x00c: return m_eedat;
		case 0x100: if (m_rdctl & 0x800) return m_cor; bad("Read", r); return 0xffff;
		case 0x10c: case 0x30c: return avail();
		case 0x30a: return 0x7ffc;
		case 0x404: return 0;
		case 0x408: return (m_w[4][4] & ~2) | (mii_out() ? 2 : 0);
		case 0x502: return m_avail;
		case 0x50a: return m_mask;
		case 0x50c: return m_enable;
		}
		return m_w[m_win][r / 2];
	}
	virtual void write_io(offs_t o, uint16_t d, uint16_t m) override
	{
		int const r = (o << 1) & 0x1f;
		if (!(m_cor & 0x3f)) return;
		if (r == 0x0e) { if (m != 0xffff) bad("byte command", r); else command(d >> 11, d & 0x7ff); return; }
		if (r >= 0x10)
		{
			if (m_win != 1) { bad("Write", r); return; }
			switch (r)
			{
			case 0x10: case 0x12: if (m & 0xff) tx(d); if (m & 0xff00) tx(d >> 8); break;
			case 0x16: m_rdctl = d; break;
			case 0x1a: if (!m_txs.empty()) m_txs.pop_front(); irq(); break;
			}
			return;
		}
		if (m_win == 1 && r == 0 && (m_rdctl & 0x800)) { m_cor = d & 0x7f; return; }
		if (m_win == 1) { bad("Write", r); return; }
		m_w[m_win][r / 2] = (m_w[m_win][r / 2] & ~m) | (d & m);
		if (m_win == 0 && r == 0x0a && (d & 0x300) == 0x200)
		{
			static const uint16_t rest[13] = { 0x0574, 0, 0, 0, 0x6d50, 0, 0x3f00, 0, 0, 0, 0, 0, 0 };
			int const i = d & 0x3f; auto const &a = get_mac();
			m_eedat = i < 3 ? a[2 * i] << 8 | a[2 * i + 1] : i < 16 ? rest[i - 3] : 0xffff;
		}
		if (m_win == 3 && r == 8 && (d & 0x4000)) phyreset();
		if (m_win == 4 && r == 8) mii(d);
	}
protected:
	virtual void device_start() override
	{
		static const char v[] = "3Com\0" "3C574-TX Fast EtherLink PC Card\0" "A\0" "001";
		m_cis = { 1, 2, 0, 0xff, 0x17, 3, 0x43, 2, 0xff, 0x20, 4, 1, 1, 0x74, 5, 0x21, 2, 6, 0 };
		m_cis.push_back(0x15); m_cis.push_back(sizeof(v) + 3); m_cis.push_back(5); m_cis.push_back(0);
		m_cis.insert(m_cis.end(), v, v + sizeof(v)); m_cis.push_back(0xff);
		m_cis.insert(m_cis.end(), { 0x1a, 6, 2, 1, 0, 0, 1, 3 });
		m_cis.insert(m_cis.end(), { 0x1b, 0x0b, 0xc1, 0x41, 0x18, 0xe5, 0x60, 0, 3, 0x1f, 0x30, 0xff, 0xff, 0xff });
		static const u8 mac[6] = { 0, 0x10, 0x4b, 0x14, 0, 1 }; set_mac(mac);
		m_tx_timer = timer_alloc(FUNC(el574_device::tx_done), this);
		m_an_timer = timer_alloc(FUNC(el574_device::an_done), this);
	}
	virtual void device_reset() override { m_cor = 0; chipreset(); m_cd1_cb(0); m_cd2_cb(0); }
private:
	void bad(const char *t, int r) { if (m_nf++ < 40) osd_printf_info("el574: BAD %s register %02x in window %d (%s)\n", t, r, m_win, machine().describe_context()); }
	void chipreset()
	{
		memset(m_w, 0, sizeof(m_w)); m_win = 0; m_mask = m_enable = m_filter = m_rdctl = 0; m_avail = 2047; m_latch = getenv("EL574_PENDING") ? 1 : 0; m_st = 0;   // like the real card: an event is pending after power-up
		
		m_rxen = m_txen = false; m_rx.clear(); m_txs.clear(); m_tq.clear(); m_tx.clear(); m_used = 0; m_w[3][0] = 0x0b; m_w[3][1] = 2;
		phyreset(); irq();
	}
	void phyreset() { m_bmcr = 0x1400; m_link = false; m_ones = 0; m_ms = 0; if (m_an_timer) m_an_timer->reset(); }
	bool connected() const { return m_link && !(m_bmcr & 0x400) && (m_w[3][4] & 0x8000) && (m_w[3][1] & 0x70) == 0x60; }
	uint16_t status() const { return ((m_rx.empty() ? 0 : 0x10) | (m_txs.empty() ? 0 : 4) | (m_st & 0x48)) & m_enable; }
	void irq() { if (status() & m_mask) m_latch = 1; m_ireq_cb((m_cor & 0x3f) && m_latch ? 1 : 0); }
	int avail() const { return 32764 - m_used; }
	void space() { if (m_avail != 2047 && avail() >= m_avail) { m_st |= 8; m_avail = 2047; } irq(); }
	uint8_t fifo() { if (m_rx.empty() || m_rpos >= ((m_rx.front().size() + 3) & ~3)) { bad("FIFO empty", 0x10); return 0xff; } auto const i = m_rpos++; return i < m_rx.front().size() ? m_rx.front()[i] : 0; }
	void tx(u8 b)
	{
		if (!m_txen) { bad("TX disabled", 0x10); return; }
		m_tx.push_back(b); m_used++;
		if (m_tx.size() < 4) return;
		int const n = (m_tx[0] | m_tx[1] << 8) & 0x7ff;
		if (m_tx.size() < 4 + ((n + 3) & ~3)) return;
		std::vector<u8> p(m_tx.begin() + 4, m_tx.begin() + 4 + n); if (p.size() < 60) p.resize(60);
		if (connected()) send(p.data(), p.size()); else if (m_nf++ < 40) osd_printf_info("el574: packet dropped, no link\n");
		if (m_tx[1] & 0x80) m_txs.push_back(0xc0);
		m_tq.push_back(m_tx.size()); m_tx.clear();
		if (m_tq.size() == 1) m_tx_timer->adjust(attotime::from_nsec(80 * m_tq[0]));
		irq();
	}
	TIMER_CALLBACK_MEMBER(tx_done) { if (m_tq.empty()) return; m_used -= m_tq.front(); m_tq.pop_front(); if (!m_tq.empty()) m_tx_timer->adjust(attotime::from_nsec(80 * m_tq[0])); space(); }
	TIMER_CALLBACK_MEMBER(an_done) { m_link = true; osd_printf_info("el574: link up (%.1f s)\n", machine().time().as_double()); }
	void command(int c, int a)
	{
		switch (c)
		{
		case 0: chipreset(); break;
		case 1: m_win = a & 7; break;
		case 3: m_rxen = false; break;
		case 4: m_rxen = true; if (m_link && bool(m_w[3][3] & 0x20) != true) osd_printf_info("el574: note: reception on, still half duplex\n"); break;
		case 5: m_rxen = false; m_rx.clear(); m_filter = 0; irq(); break;
		case 8: if (!m_rx.empty()) m_rx.pop_front(); m_rpos = 0; irq(); break;
		case 9: m_txen = true; break;
		case 10: m_txen = false; break;
		case 11: m_txen = false; m_tx.clear(); m_tq.clear(); m_txs.clear(); m_used = 0; m_avail = 2047; irq(); break;
		case 12: m_st |= 0x40; irq(); break;
		case 13: if (a & 1) { m_latch = 0; m_ireq_cb(0); } m_st &= ~(a & 0x48); irq(); break;
		case 14: m_mask = a; irq(); break;
		case 15: m_enable = a; irq(); break;
		case 16: m_filter = a & 15; break;
		case 18: m_avail = a; if (m_txen || a != 2047) space(); m_avail = a; break;
		}
	}
	bool mii_out() const { return m_ms == 2 && m_mn ? m_out >> 16 ? true : m_mn == 1 ? false : m_mn <= 17 ? BIT(m_out, 17 - m_mn) : true : true; }
	void mii(uint16_t d)
	{
		bool const rising = (d & 1) && !m_clk; m_clk = d & 1;
		if (!rising) return;
		if (!(m_w[3][4] & 0x8000)) { bad("MII not enabled", 8); return; }
		int const b = BIT(d, 1);
		if (m_ms == 2) { if (++m_mn >= 18) { m_ms = 0; m_ones = 0; } return; }
		if (m_ms == 0) { if (b) m_ones++; else { if (m_ones >= 32) { m_ms = 1; m_mb = 0; m_mn = 1; } m_ones = 0; } return; }
		m_mb = m_mb << 1 | b; m_mn++;
		if (m_ms == 1 && m_mn == 14)
		{
			int const op = (m_mb >> 10) & 15, phy = (m_mb >> 5) & 31, reg = m_mb & 31;
			if (op == 6) { m_ms = 2; m_mn = 0; m_out = phy ? 0x10000 : phyreg(reg); }
			else if (op != 5) { m_ms = 0; }
		}
		else if (m_ms == 1 && m_mn == 32)
		{
			int const phy = (m_mb >> 23) & 31, reg = (m_mb >> 18) & 31; uint16_t const v = m_mb;
			if (!phy && reg == 0) { if (v & 0x8000) phyreset(); else { m_bmcr = v & ~0x200; if (v & 0x200) { m_link = false; m_an_timer->adjust(attotime::from_msec(1500)); } } }
			m_ms = 0;
		}
	}
	uint16_t phyreg(int r) const
	{
		switch (r)
		{
		case 0: return m_bmcr;
		case 1: return 0x7849 | (m_link ? 0x24 : 0);
		case 2: return 0x000e; case 3: return 0x7143;
		case 4: return 0x01e1; case 5: return m_link ? 0x45e1 : 0; case 6: return 1;
		}
		return 0;
	}
	std::vector<u8> m_cis, m_tx; std::deque<std::vector<u8>> m_rx; std::deque<int> m_tq; std::deque<u8> m_txs;
	emu_timer *m_tx_timer = nullptr, *m_an_timer = nullptr; uint16_t m_w[8][8]; uint16_t m_mask = 0, m_enable = 0, m_filter = 0, m_rdctl = 0, m_avail = 2047, m_eedat = 0, m_st = 0, m_bmcr = 0;
	u8 m_cor = 0; int m_win = 0, m_latch = 0, m_used = 0, m_nf = 0, m_lost = 0, m_ones = 0, m_ms = 0, m_mn = 0; size_t m_rpos = 0; u32 m_mb = 0, m_out = 0; bool m_rxen = false, m_txen = false, m_link = false, m_clk = false;
};
DEFINE_DEVICE_TYPE(PCCARD_EL574, el574_device, "el574", "3Com 3C574-TX PC Card")
el574_device::el574_device(const machine_config &c, const char *t, device_t *o, uint32_t k) : device_t(c, PCCARD_EL574, t, o, k), device_pccard_interface(c, *this), device_network_interface(c, *this, 100) {}
