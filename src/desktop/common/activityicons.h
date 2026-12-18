// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtWidgets>
#include "theme.h"
enum class Activity { Files, Search, History, Run, Settings, Previous, Next, Original, Split, ExpandAll, CollapseAll, Source, Preview, Branch, Refresh, CommitMessage, Debug, Stop, Continue, StepOver, Clear, Terminal, Json, NewSession };
inline QIcon activityIcon(Activity kind) {
    QPixmap pix(48, 48);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(QPen(QColor("#c0c6cf"), 1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    switch (kind) {
    case Activity::Json: {
        QPainterPath braces;
        braces.moveTo(9, 3);
        braces.cubicTo(3, 3, 9, 12, 3, 12);
        braces.cubicTo(9, 12, 3, 21, 9, 21);
        p.drawPath(braces);
        p.translate(24, 0);
        p.scale(-1, 1);
        p.drawPath(braces);
        break;
    }
    case Activity::Terminal:
        p.drawRoundedRect(QRectF(3,4,18,16),2,2);
        p.drawPolyline(QPolygonF{{7,9},{10,12},{7,15}});p.drawLine(13,15,17,15);break;
    case Activity::NewSession:
        p.drawLine(5,12,19,12);p.drawLine(12,5,12,19);break;
    case Activity::Refresh:
        p.drawArc(QRectF(5,5,14,14),40*16,290*16);p.drawPolyline(QPolygonF{{16,3},{20,7},{15,8}});break;
    case Activity::CommitMessage:
        p.drawRoundedRect(QRectF(4,3,16,18),2,2);p.drawLine(8,8,16,8);p.drawLine(8,12,16,12);p.drawLine(8,16,13,16);break;
    case Activity::Branch:
        p.drawEllipse(QPointF(7,5),2,2);p.drawEllipse(QPointF(7,19),2,2);p.drawEllipse(QPointF(17,5),2,2);
        p.drawLine(7,7,7,17);p.drawLine(17,7,17,10);p.drawLine(17,10,7,15);
        break;
    case Activity::Files:
        p.drawRoundedRect(QRectF(7, 6, 13, 15), 1, 1);
        p.drawPolyline(QPolygonF{{4, 17}, {4, 3}, {16, 3}});
        break;
    case Activity::Search:
        p.drawEllipse(QRectF(3, 3, 13, 13));
        p.drawLine(15, 15, 21, 21);
        break;
    case Activity::History:
        p.drawArc(QRectF(4, 4, 16, 16), 0, 310 * 16);
        p.drawPolyline(QPolygonF{{2, 9}, {4, 13}, {8, 10}});
        p.drawPolyline(QPolygonF{{12, 7}, {12, 12}, {16, 14}});
        break;
    case Activity::Debug:
        p.drawRoundedRect(QRectF(7,6,10,13),4,4);p.drawLine(QPointF(9,3),QPointF(11,6));p.drawLine(QPointF(15,3),QPointF(13,6));
        for(int y:{8,12,16}){p.drawLine(QPointF(3,y),QPointF(7,y+1));p.drawLine(QPointF(17,y+1),QPointF(21,y));}break;
    case Activity::Continue:
        p.drawLine(5,5,5,19);p.drawPolygon(QPolygonF{{9,5},{20,12},{9,19}});break;
    case Activity::StepOver:
        p.drawArc(QRectF(5,4,14,12),0,180*16);
        p.drawPolyline(QPolygonF{{16,8},{19,11},{22,8}});
        p.drawLine(6,18,18,18);break;
    case Activity::Clear:
        p.drawLine(5,6,19,6);p.drawLine(9,3,15,3);
        p.drawRoundedRect(QRectF(7,6,10,15),1.5,1.5);p.drawLine(10,10,10,17);p.drawLine(14,10,14,17);break;
    case Activity::Stop:
        p.setPen(QPen(QColor(theme::stop),1.55,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.drawRoundedRect(QRectF(6,6,12,12),1.5,1.5);break;
    case Activity::Run:
        p.drawPolygon(QPolygonF{{6, 4}, {20, 12}, {6, 20}});
        break;
    case Activity::Previous:
        p.drawPolyline(QPolygonF{{6, 15}, {12, 9}, {18, 15}});
        break;
    case Activity::Next:
        p.drawPolyline(QPolygonF{{6, 9}, {12, 15}, {18, 9}});
        break;
    case Activity::Original:
        p.drawRoundedRect(QRectF(3, 4, 18, 16), 2, 2);
        p.drawLine(7, 9, 17, 9);
        p.drawLine(7, 13, 14, 13);
        break;
    case Activity::Split:
        p.drawRoundedRect(QRectF(3, 4, 18, 16), 2, 2);
        p.drawLine(12, 4, 12, 20);
        break;
    case Activity::ExpandAll:
        p.drawPolyline(QPolygonF{{6,8},{12,3},{18,8}});
        p.drawPolyline(QPolygonF{{6,16},{12,21},{18,16}});
        break;
    case Activity::CollapseAll:
        p.drawPolyline(QPolygonF{{6,3},{12,8},{18,3}});
        p.drawPolyline(QPolygonF{{6,21},{12,16},{18,21}});
        break;
    case Activity::Source:
        p.drawLine(5,6,19,6);p.drawLine(5,10,16,10);p.drawLine(5,14,19,14);p.drawLine(5,18,14,18);
        break;
    case Activity::Preview:
        p.drawRoundedRect(QRectF(3,4,18,16),2,2);
        p.drawEllipse(QPointF(16,9),1.5,1.5);
        p.drawPolyline(QPolygonF{{5,17},{10,11},{14,15},{17,12},{20,16}});
        break;
    case Activity::Settings:
        for (int i = 0; i < 3; i++) {
            int y = 5 + 7 * i, x = i == 1 ? 15 : 9;
            p.drawLine(3, y, x - 3, y);
            p.drawLine(x + 3, y, 21, y);
            p.drawEllipse(QPointF(x, y), 2.6, 2.6);
        }
        break;
    }
    p.end();
    pix.setDevicePixelRatio(2);
    return QIcon(pix);
}
