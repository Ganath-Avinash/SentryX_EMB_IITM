import { Incident } from '../models/Incident.js';

// POST /api/incidents — log a crash/pothole/braking event
export const createIncident = async (req, res, next) => {
  try {
    const { userId, lat, lng, gForce, type, sosSent, cancelled, notes } = req.body;
    if (!userId) return res.status(400).json({ error: 'userId is required' });
    const incident = await Incident.create({ userId, lat, lng, gForce, type, sosSent, cancelled, notes });
    res.status(201).json({ ok: true, incident });
  } catch (err) { next(err); }
};

// GET /api/incidents/:userId — get last 50 incidents for a user
export const getIncidents = async (req, res, next) => {
  try {
    const { userId } = req.params;
    const incidents = await Incident.find({ userId })
      .sort({ timestamp: -1 })
      .limit(50)
      .lean();
    res.json({ ok: true, incidents });
  } catch (err) { next(err); }
};

// DELETE /api/incidents/:id — delete a specific incident
export const deleteIncident = async (req, res, next) => {
  try {
    await Incident.findByIdAndDelete(req.params.id);
    res.json({ ok: true });
  } catch (err) { next(err); }
};
