import mongoose from 'mongoose';

const incidentSchema = new mongoose.Schema({
  userId:    { type: String, required: true, index: true },
  timestamp: { type: Date,   default: Date.now, index: true },
  lat:       { type: Number, default: null },
  lng:       { type: Number, default: null },
  gForce:    { type: Number, default: null },
  type:      { type: String, enum: ['CRASH_FALL', 'POTHOLE', 'HARD_BRAKING', 'TEST'], default: 'CRASH_FALL' },
  sosSent:   { type: Boolean, default: false },
  cancelled: { type: Boolean, default: false },
  notes:     { type: String, default: '' },
}, { versionKey: false });

export const Incident = mongoose.model('Incident', incidentSchema);
